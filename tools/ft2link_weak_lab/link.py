"""Half-duplex lab link. The channel alone knows the applied SNR."""
import argparse
import csv
import sys
import numpy as np

from adaptive import pack, receive, wave
from audio_channel import simulate, BASE_RATE
from ack import ack_wave, hear_ack


class Controller:
    """Start conservatively. Infer the reciprocal path from a matching ACK."""
    def __init__(self, fixed=False):
        self.level = 5
        self.fixed = fixed

    def feedback(self, estimate):
        if self.fixed:
            return
        if estimate is None:
            self.level = min(5, self.level+2)
            return
        # A small margin on upgrades prevents alternating between neighbours.
        for level, cutoff in enumerate((-10., -13.5, -17., -20., -22., -np.inf)):
            if estimate >= cutoff + (.7 if level < self.level else 0.):
                self.level = level
                return


class Receiver:
    """One bounded, ordered transfer. Redeliver ACKs without duplicating text."""
    def __init__(self):
        self.last = self.soft = self.remaining = None
        self.received = bytearray()
        self.duplicates = 0

    def listen(self, rx):
        result = receive(rx, rv=None, prior=self.soft, rescue=True)
        packet = result.packet
        if packet is None:
            if result.scores is not None:
                self.soft = result.scores
            return None
        seq = int.from_bytes(packet[:2], 'big')
        if packet == self.last:
            self.duplicates += 1
        elif self.last is None:
            # 24-byte HELLO block carries protocol, size and station IDs.
            if packet[2:6] != b'FL01' or packet[8:17] != b'RX-STN   ':
                return None
            self.remaining = int.from_bytes(packet[6:8], 'big')
        elif not self.remaining or seq != (int.from_bytes(self.last[:2], 'big')+1) % 65536:
            return None
        else:
            size = min(24, self.remaining)
            self.received.extend(packet[2:2+size])
            self.remaining -= size
        self.soft = None
        self.last = packet
        return ack_wave(packet, result.level)


def transfer(message, seed, trace, fixed=False, erase_ack=None, asymmetric=0):
    """Use separate receive windows for data and confirmation, no radio I/O."""
    if not 0 < len(message) <= 65535:
        raise ValueError("expected 1..65535 application bytes")
    rng = np.random.default_rng(seed)
    start = int(rng.integers(65536))
    hello = b'FL01' + len(message).to_bytes(2, 'big') + b'RX-STN   TX-STN   '
    frames = [hello] + [message[i:i+24].ljust(24, b'\0') for i in range(0, len(message), 24)]
    receiver = Receiver()
    sender = Controller(fixed)
    history = []
    elapsed = 0.
    for seq, payload in enumerate(frames):
        packet = pack((start+seq) % 65536, payload)
        for attempt in range(3):
            # Reserve the last attempt for a sudden fall across all six rates.
            level = 5 if attempt == 2 else sender.level
            z = wave(packet, level, rv=attempt%2)
            # Support identical wall-clock scenarios across different protocols.
            snr = trace(elapsed) if callable(trace) else trace[seq % len(trace)]
            rng = np.random.default_rng([seed, seq, attempt, 0])
            rx = simulate(z, snr, rng, hf=True)[0]
            reply = receiver.listen(rx)
            silence = reply is None or erase_ack == (seq, attempt)
            expected = ack_wave(packet, level)
            channel = np.random.default_rng([seed, seq, attempt, 1])
            back = simulate(expected if silence else reply, snr + asymmetric, channel,
                            hf=True, noise_only=silence)[0]
            elapsed += (len(rx)+len(back))/BASE_RATE
            estimate = hear_ack(back, packet, level)
            sender.feedback(estimate)
            confirmed = estimate is not None
            history.append((seq, attempt, snr, level, confirmed))
            if confirmed:
                if receiver.last != packet or silence:
                    raise AssertionError("incorrect confirmation")
                break
        else:
            return False, elapsed, history, receiver.duplicates
    if bytes(receiver.received) != message:
        raise AssertionError("delivered bytes differ")
    return True, elapsed, history, receiver.duplicates


def benchmark(n):
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("condition", "policy", "sessions", "complete", "attempts", "missed_ack",
                  "duplicates_suppressed", "total_s", "useful_bps", "level_0_to_5_counts"))
    for name, trace in [('weak', [-24]), ('variable', [-24,-21,-17,-12,-8,-8,-16,-24,-21,-12]),
                        ('strong', [-8])]:
        for fixed in (True, False):
            duration = 0.
            done = duplicates = no_ack = 0
            levels = np.zeros(6, dtype=int)
            for i in range(n):
                payload = np.random.default_rng([790, i]).bytes(200)
                success, seconds, log, dup = transfer(payload, 105412+i, trace, fixed)
                duration += seconds
                done += success
                duplicates += dup
                for _, _, _, level, ack in log:
                    levels[level] += 1
                    no_ack += not ack
            out.writerow((name, "fixed" if fixed else "adaptive", n, done, sum(levels),
                          no_ack, duplicates, round(duration, 2), round(done*1600/duration, 3),
                          "/".join(map(str, levels))))
            sys.stdout.flush()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--sessions", type=int, default=10)
    benchmark(parser.parse_args().sessions)
