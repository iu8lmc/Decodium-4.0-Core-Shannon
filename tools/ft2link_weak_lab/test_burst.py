"""Deterministic PCM integration tests for the adaptive transport."""
import unittest
import zlib
import numpy as np

import adaptive
from audio_channel import simulate
import burst
import swift


def greeting(sid, raw):
    body = burst.HELLO.pack(0xa0, burst.SOURCE, burst.DEST, len(raw), len(raw),
                            zlib.crc32(raw), raw[:9])
    return adaptive.pack(sid, body, b"OPEN")


class BurstTest(unittest.TestCase):
    def setUp(self):
        self.rng = np.random.default_rng(3492)

    def test_isolation_and_sequence_wrap(self):
        raw = self.rng.bytes(33)
        sid = 65529
        seq = (sid + 10) % 65536
        hello = greeting(sid, raw)
        foreign = greeting(seq, self.rng.bytes(90))
        remote = burst.Receiver(False)

        def send(frame):
            return remote.listen(simulate(swift.wave(frame, 0), -5, self.rng, True)[1])

        self.assertIsNotNone(send(hello))
        # A foreign OPEN whose sequence happens to match the next byte
        # must neither advance the buffer nor receive an acknowledgement.
        self.assertIsNone(send(foreign))
        self.assertIsNone(send(adaptive.pack(seq, raw[9:], b"DATA"+foreign[:26])))
        self.assertEqual(remote.buffer, raw[:9])
        self.assertIsNotNone(send(adaptive.pack(seq, raw[9:], b"DATA"+hello[:26])))
        self.assertEqual(remote.message, raw)

    def test_segments(self):
        raw = self.rng.bytes(1000)
        hello = greeting(10, raw)
        remote = burst.Receiver(True)
        self.assertIsNotNone(remote.listen(simulate(swift.wave(hello, 0), 0, self.rng, True)[1]))
        sig = zlib.crc32(hello[:26])
        def segment(idx, n, remaining, key=sig):
            return burst.SEGMENT.pack(key, idx, n, 15, remaining) + raw[idx:idx+n]
        start, end = segment(9, 500, 2), segment(509, 491, 1)
        for group in ([start], [end], [start, start], [start, segment(508, 491, 1)],
                      [segment(9, 500, 2, sig^1), end], [start, end[:-1]],
                      [start, end[:-1]+bytes([raw[-1]^16])]):
            self.assertIsNone(remote._segments(group, True))
            self.assertEqual(remote.buffer, raw[:9])
        self.assertIsNone(remote._segments([start, end], False))
        self.assertIsNotNone(remote._segments([start, end], True))
        self.assertEqual(remote.message, raw)

    def test_boundaries_and_utf8(self):
        for size in (1, 9, 10, 200, 4096, 4097, 4098, 65535):
            raw = self.rng.bytes(size)
            result = burst.transfer(raw, size, [25], filtered=True, compress=False)
            self.assertEqual(result.received, raw)
            self.assertLessEqual(max(result.modes), 13)
            if size in (4096, 4097):
                self.assertEqual(result.modes, [5, 13])
        raw = "Qui è tutto pronto. Mi ricevi? 73 👋 ".encode()*10
        result = burst.transfer(raw, 53, [-8])
        self.assertEqual(result.received, raw)
        self.assertLess(result.packed_size, len(raw))
        for bad in (b"", bytes(65536)):
            self.assertRaises(ValueError, burst.transfer, bad, 53, [25])

    def test_lost_ack_changes_frame_size(self):
        for size, snr, wide, lost in [(100, -8, False, (0,0)), (100, -8, False, (1,0)),
                                      (64000, 30, True, (1,0)), (9000, 25, False, (1,0))]:
            raw = self.rng.bytes(size)
            result = burst.transfer(raw, 409, [snr], wide, drop_ack={lost})
            self.assertEqual(result.received, raw)
            self.assertGreaterEqual(result.duplicates, 1)
        result = burst.transfer(b"unacknowledged", 114, [0],
                                drop_ack={(0, i) for i in range(4)})
        self.assertFalse(result.complete)
        self.assertEqual(result.missed, 4)

    def test_short_profiles(self):
        for mode in range(6, 16):
            raw = self.rng.bytes(30)
            result = burst.transfer(raw, 1517+mode, [30], wide_ok=mode >= 14,
                                    recent_mode=mode, filtered=True, compress=False)
            self.assertEqual(result.received, raw)
            self.assertEqual(result.modes, [mode])

    def test_recent_rate_can_go_stale(self):
        raw = self.rng.bytes(200)
        first = burst.transfer(raw, 381, [30], True)
        self.assertEqual(first.next_mode, 15)
        for db, loss in [(30, set()), (30, {(0,0)}), (-8, set()), (-24, set())]:
            r = burst.transfer(raw, 423, [db], True, recent_mode=first.next_mode, drop_ack=loss)
            self.assertEqual(r.received, raw)
            if db == 30 and not loss:
                self.assertEqual(r.modes, [15])
                self.assertLess(r.elapsed, first.elapsed)
            else:
                self.assertGreater(r.missed, 0)
                self.assertIn(5, r.modes)

    def test_rate_limit_and_asymmetry(self):
        self.assertEqual(burst.select(40, False), 13)
        self.assertEqual(burst.select(40, True), 15)
        self.assertEqual([burst.select(t, True) for t in burst.MIN_SNR], list(range(16)))
        data = self.rng.bytes(600)
        for snr in (-7, -10):
            result = burst.transfer(data, 53, [snr], reverse_db=5)
            self.assertEqual(result.received, data)
            self.assertLessEqual(result.missed, 2)
            self.assertLess(result.elapsed, 100)

    def test_filtered_weak_and_noise(self):
        data = self.rng.bytes(200)
        result = burst.transfer(data, 53, [-24], filtered=True)
        self.assertEqual(result.received, data)
        rx = burst.Receiver(True)
        for audio in (np.zeros(12000, np.int16), self.rng.integers(-3000, 3000, 100000, dtype=np.int16)):
            self.assertIsNone(rx.listen(audio))
        self.assertIsNone(rx.header)


if __name__ == "__main__":
    unittest.main()
