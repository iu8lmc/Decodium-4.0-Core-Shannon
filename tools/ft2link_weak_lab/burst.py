"""Experimental ordered FT2-Link transport for two lab endpoints.

The only interface between the peers is burst-window PCM. The data receiver
searches the enabled bandwidths, profiles and start time. No radio I/O.
"""
from dataclasses import dataclass
from functools import partial
import struct
import zlib

import numpy as np

import adaptive
from ack import ack_wave, hear_ack
from audio_channel import BASE_RATE, AUDIO_RATE, simulate, from_audio
import fast_qam
import mid
import swift
import textcodec
import wide


# A transfer uses preassigned three-byte station IDs. Sequence zero in the
# transfer is a HELLO containing the first nine data bytes and object CRC.
HELLO = struct.Struct("!B3s3sHHI9s")
SEGMENT = struct.Struct("!IHHBB")
SOURCE, DEST = b"TX1", b"RX1"
# Indices 0..5 denote the weak profiles in ascending order of speed.
# 6..11 are mid, 12..13 are 400 baud QAM, 14..15 are 1800 baud QAM.
MIN_SNR = (-np.inf, -21.8, -19.8, -16.8, -13.1, -10.6,
           -9.8, -6.8, -3.8, .2, 5.2, 10.2, 15.5, 20., 22., 27.)


def clip_envelope(z, peak_db):
    """Limit TX envelope amplitude at a specified headroom over RMS."""
    limit = np.sqrt(np.mean(abs(z)**2))*10**(peak_db/20)
    return z * np.minimum(1., limit / np.maximum(abs(z), 1.e-10))


def bandlimit(pcm, width):
    """Simulate a fixed ideal receiver passband on an entire PCM window."""
    spectrum = np.fft.rfft(pcm)
    hz = np.fft.rfftfreq(len(pcm), 1/AUDIO_RATE)
    spectrum[abs(hz-1500) > width/2] = 0
    audio = np.fft.irfft(spectrum, n=len(pcm))
    return np.clip(np.rint(audio), -32768, 32767).astype(np.int16)


def select(snr, wide_ok):
    return max(i for i, floor in enumerate(MIN_SNR)
               if (wide_ok or i < 14) and snr >= floor)


def _token(header, prefix):
    # One confirmation covers exactly the contiguous bytes just delivered.
    key = header[:17] + struct.pack("!HI", len(prefix), zlib.crc32(prefix))
    return (b"F3ACK" + key).ljust(30, b"\0")


def _feedback(rx, key, level, bandwidth=BASE_RATE):
    estimate = hear_ack(rx, key, level, bandwidth=bandwidth)
    if estimate is None:
        return None
    # Measure noise inside even a 500 Hz RX filter. The guard either side
    # of the detected ACK belongs to this receive window. Exclude filter tails.
    probe = ack_wave(key, level)
    _, start, hz = adaptive.acquire(rx, probe)
    n = len(probe)
    guard = np.r_[rx[:max(0, start-24)], rx[start+n+24:]]
    if len(guard) < 120:
        return estimate
    freq = abs(np.fft.fftfreq(len(guard), 1/BASE_RATE))
    noise = np.mean(abs(np.fft.fft(guard)[freq < 225])**2)/len(guard)
    y = rx[start:start+n] * np.exp(-2j*np.pi*hz*np.arange(n)/BASE_RATE)
    projection = abs(np.dot(y, probe))**2 / np.sum(probe**2)
    ratio = (projection/max(noise, 1.e-20)-1)/n * BASE_RATE/2500
    return float(10*np.log10(max(1.e-8, ratio)))


def _data_wave(data, mode):
    if mode < 12:
        size = next(n for n in mid.SIZES if n >= len(data))
        return mid.wave(data.ljust(size, b"\0"), mode-6)
    return fast_qam.wave(data, bits=8 if mode % 2 else 6)


def _batch(header, start, data, mode):
    # Cap grouped QAM turns at 28.5 s of continuous data.
    if mode < 12:
        size = 960 if mode >= 8 else 236
    else:
        # Including the ten-byte segment header, 4088 data bytes fit a
        # single long QAM frame. Combined with HELLO that covers 4 KiB.
        size = fast_qam.PAYLOAD
    cap = size - SEGMENT.size
    count = min(5 if mode >= 14 else 2 if mode == 13 else 1, (len(data)+cap-1)//cap)
    waves = []
    pos = 0
    for i in range(count):
        part = data[pos:pos+cap]
        head = SEGMENT.pack(zlib.crc32(header[:26]), start+pos, len(part), mode, count-i)
        segment = head + part
        waves.append(_data_wave(segment, mode))
        pos += len(part)
    return np.concatenate(waves), pos


def _qam_batch(rx, is_wide):
    # Blind acquisition of the first frame supplies the cadence of the rest.
    for offset in range(0, wide.RATE if is_wide else 1, 1100):
        first = fast_qam.receive(rx[offset:])
        if first is None:
            continue
        if len(first) < SEGMENT.size:
            return []
        if (len(first) >= 30 and first[3:9] == SOURCE+DEST
                and zlib.crc32(b"OPEN"+first[:26]) == int.from_bytes(first[26:30], "big")):
            return [first]
        bits, lag, _, _ = fast_qam._acquire(rx[offset:])
        mode, count = SEGMENT.unpack_from(first)[3:]
        expected = (14 if is_wide else 12) + (bits == 8)
        limit = 5 if is_wide else 2 if bits == 8 else 1
        if mode != expected or not 1 <= count <= limit:
            return []
        packets = [first]
        if count == 1:
            return packets
        step = len(_data_wave(first, mode))
        for i in range(1, count):
            # Leave a short leading margin for the timing search.
            packet = fast_qam.receive(rx[offset+lag+i*step-16:])
            if packet is None:
                return []
            packets.append(packet)
        return packets
    return []


class Receiver:
    def __init__(self, wide_ok):
        self.wide_ok = wide_ok
        self.header = self.soft = self.message = None
        self.buffer = bytearray()
        self.duplicates = 0

    def _accept(self, start, data, ack_level):
        if not data or start > len(self.buffer) or start+len(data) > self.size:
            return None
        overlap = min(len(data), len(self.buffer)-start)
        if self.buffer[start:start+overlap] != data[:overlap]:
            return None
        if overlap:
            self.duplicates += 1
        updated = self.buffer + data[overlap:]
        if len(updated) == self.size and self.message is None:
            try:
                raw = textcodec.decode(self.kind, bytes(updated), self.raw_size)
            except ValueError:
                return None
            if len(raw) != self.raw_size or zlib.crc32(raw) != self.crc:
                return None
            self.message = raw
        self.buffer = updated
        self.soft = None
        return ack_wave(_token(self.header, updated[:start+len(data)]), ack_level)

    def _slow(self, rx):
        # A session-specific data CRC excludes other greetings and data.
        # The only greeting accepted again is the original HELLO after ACK loss.
        context = b"DATA"+self.header[:26] if self.header else b"OPEN"
        verify = partial(adaptive.check, context=context, duplicate=self.header)
        result = swift.receive(rx, rv=None, prior=self.soft, verify=verify)
        if result.packet is None:
            if result.scores is not None:
                self.soft = result.scores
            return None
        packet = result.packet
        seq = int.from_bytes(packet[:2], "big")
        if self.header is None or self.header == packet:
            return self._open(packet, result.level)
        start = (seq-self.session-1) % 65536
        if start >= self.size:
            return None
        return self._accept(start, packet[2:2+min(24, self.size-start)], result.level)

    def _open(self, packet, level, tail=None):
        tag, src, dst, size, raw_size, crc, prefix = HELLO.unpack(packet[2:26])
        if (not 0xa0 <= tag <= 0xa3 or src != SOURCE or dst != DEST
                or not 1 <= size <= raw_size):
            return None
        payload = prefix[:size]
        if tail is not None:
            if len(tail) < size-len(payload):
                return None
            payload += tail[:size-len(payload)]
        self.session = int.from_bytes(packet[:2], "big")
        self.header = packet
        self.size, self.raw_size, self.crc, self.kind = size, raw_size, crc, tag-0xa0
        response = self._accept(0, payload, level)
        if response is None:
            self.header = None
        return response

    def _fast(self, packets, is_wide):
        # A recently heard station may send a complete small message along
        # with its greeting. A lost ACK can still fall back to a plain HELLO.
        if self.header is None:
            if len(packets) != 1 or len(packets[0]) < 30:
                return None
            packet = packets[0]
            if zlib.crc32(b"OPEN"+packet[:26]) != int.from_bytes(packet[26:30], "big"):
                return None
            return self._open(packet[:30], 0, packet[30:])
        return self._segments(packets, is_wide)

    def _segments(self, packets, is_wide):
        if not packets or any(len(p) < SEGMENT.size for p in packets):
            return None
        parts = bytearray()
        _, first, _, mode, _ = SEGMENT.unpack_from(packets[0])
        if not 6 <= mode <= 15 or is_wide != (mode >= 14):
            return None
        for i, packet in enumerate(packets):
            sid, pos, n, rate, count = SEGMENT.unpack_from(packet)
            if (sid != zlib.crc32(self.header[:26]) or pos != first+len(parts) or count != len(packets)-i
                    or rate != mode or not 0 < n <= len(packet)-SEGMENT.size):
                return None
            parts.extend(packet[SEGMENT.size:SEGMENT.size+n])
        return self._accept(first, parts, 0)

    def listen(self, pcm):
        rx = from_audio(pcm)
        if self.wide_ok:
            group = _qam_batch(wide.demodulate(pcm), True)
            if group:
                return self._fast(group, True)
        group = _qam_batch(rx, False)
        if group:
            return self._fast(group, False)
        packet = mid.receive(rx)
        if packet is not None:
            return self._fast([packet], False)
        return self._slow(rx)


@dataclass
class Outcome:
    complete: bool
    elapsed: float
    modes: list
    missed: int
    duplicates: int
    packed_size: int
    received: bytes = b""
    next_mode: int = 5


def transfer(message, seed, trace, wide_ok=False, compress=True,
             drop_ack=(), reverse_db=0, hf=True, filtered=False, recent_mode=5,
             peak_db=None, backoff=True):
    """Cold start plus payload and confirmations. The simulator owns trace."""
    if not isinstance(message, bytes) or not 1 <= len(message) <= 65535:
        raise ValueError("expected 1..65535 bytes")
    session = int(np.random.default_rng(seed).integers(65536))
    kind, body = textcodec.encode(message) if compress else (0, message)
    hello = HELLO.pack(0xa0+kind, SOURCE, DEST, len(body), len(message),
                       zlib.crc32(message), body[:9])
    header = adaptive.pack(session, hello, b"OPEN")
    remote = Receiver(wide_ok)
    elapsed = missed = pos = turn = 0
    modes = []
    # Try a short greeting, then the most robust profile if unanswered.
    ceiling = 15 if wide_ok else 13
    recent = max(0, min(recent_mode, ceiling))
    # Bound speculative transmissions to a single short frame. A stale
    # estimate cannot force a long file transmission before the first ACK.
    limit = (222 if recent >= 12 else 236) - len(header) + 9
    chosen = recent if recent <= 5 or len(body) <= limit else 5
    clean = 0
    cooldown = 3
    last_miss = None
    while pos < len(body):
        for retry in range(4):
            mode = (chosen, max(0, chosen-1), max(0, chosen-3), 0)[retry]
            if backoff and retry == 2 and chosen == 15:
                # A weak wide-band path can still support narrow 64-QAM.
                # Try a mid-rate frame before a full return to mode zero.
                mode = 10
            if not pos and retry:
                mode = 5 if retry == 1 and chosen > 5 else 0
            if not pos and mode >= 6:
                packet = header + body[9:]
                z = _data_wave(packet, mode)
                n = len(body)
            elif mode >= 6:
                z, n = _batch(header, pos, body[pos:], mode)
            else:
                n = min(24 if pos else 9, len(body)-pos)
                packet = adaptive.pack((session+pos+1) % 65536,
                                       body[pos:pos+n].ljust(24, b'\0'),
                                       b"DATA"+header[:26]) if pos else header
                z = swift.wave(packet, 5-mode, rv=retry%2)
            if peak_db is not None:
                z = clip_envelope(z, peak_db)
            modes.append(mode)
            snr = trace(elapsed) if callable(trace) else trace[turn % len(trace)]
            rng = np.random.default_rng([seed, turn, retry, 0])
            pcm = (wide.channel(z, snr, rng, hf) if mode >= 14 else
                   simulate(z, snr, rng, hf)[1])
            width = 2300 if wide_ok else 500
            response = remote.listen(bandlimit(pcm, width) if filtered else pcm)
            level = max(0, 5-mode)
            token = _token(header, body[:pos+n])
            silent = response is None or (turn, retry) in drop_ack
            reply = ack_wave(token, level) if silent else response
            rng = np.random.default_rng([seed, turn, retry, 1])
            back, audio, _ = simulate(reply, snr + reverse_db, rng, hf, noise_only=silent)
            if filtered:
                back = from_audio(bandlimit(audio, width))
            elapsed += len(pcm)/AUDIO_RATE + len(back)/BASE_RATE
            estimate = _feedback(back, token, level, width if filtered else BASE_RATE)
            if estimate is not None:
                if silent or remote.buffer[:pos+n] != body[:pos+n]:
                    raise AssertionError("false positive acknowledgement")
                # A strong return path need not mean a strong outbound path.
                # Remember the last successful fallback. Probe one step faster
                # only after a run of confirmations at the ceiling.
                if pos and retry:
                    if backoff and chosen >= 12 and mode >= 10:
                        # Re-probing with 8-20 kB after a failure can cost
                        # more air time than staying at 64-QAM for the file.
                        cooldown = 16 if last_miss == chosen else 3
                    else:
                        cooldown = 3
                    last_miss = chosen
                    ceiling, clean = mode, 0
                    # A final rescue at mode zero can follow just one
                    # lost group. Keep a conservative route back if the
                    # newly measured return path still supports it.
                    if backoff and mode == 0 and chosen >= 10:
                        ceiling = max(0, min(10, select(estimate, wide_ok)-4))
                elif pos and mode == ceiling:
                    clean += 1
                    if clean == cooldown:
                        ceiling, clean = min(ceiling+1, 15 if wide_ok else 13), 0
                chosen = min(ceiling, select(estimate, wide_ok))
                pos += n
                turn += 1
                break
            missed += 1
        else:
            return Outcome(False, elapsed, modes, missed, remote.duplicates, len(body))
    if remote.message != message:
        raise AssertionError("incorrect reassembly")
    return Outcome(True, elapsed, modes, missed, remote.duplicates, len(body), remote.message, chosen)
