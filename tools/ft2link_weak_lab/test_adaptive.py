"""Small deterministic regression checks, without sound devices."""
import unittest
import numpy as np

from ack import ack_wave, hear_ack
from adaptive import check, pack, receive, wave
from audio_channel import from_audio, simulate, to_audio
import fec64
from link import Controller, Receiver, transfer


class AdaptiveTest(unittest.TestCase):
    def setUp(self):
        self.payload = bytes(range(24))
        self.packet = pack(12, self.payload)

    def test_six_levels_and_redundancy(self):
        for level in range(6):
            for rv in (0, 1):
                with self.subTest(level=level, rv=rv):
                    x = to_audio(wave(self.packet, level, rv))
                    r = receive(from_audio(np.pad(x, (7314, 5886))), rv=None, rescue=True)
                    self.assertEqual((r.packet, r.level, r.version), (self.packet, level, rv))

    def test_crc_even_when_parity_passes(self):
        bad = self.packet[:-1] + bytes([self.packet[-1] ^ 16])
        scores = 20*np.eye(64)[fec64.encode(bad)]
        self.assertEqual(fec64.decode(scores), bad)
        self.assertIsNone(check(scores))

    def test_short_and_silent(self):
        for size in (0, 1000, 70000):
            self.assertIsNone(receive(np.zeros(size), rv=None).packet)

    def test_ack_matches_only_outstanding_block(self):
        reply = ack_wave(self.packet, 5)
        y = simulate(reply, -24, np.random.default_rng(42), True)[0]
        self.assertIsNotNone(hear_ack(y, self.packet, 5))
        self.assertIsNone(hear_ack(y, pack(13, self.payload), 5))

    def test_lost_ack_does_not_duplicate_bytes(self):
        for lost in ((0, 0), (1, 0), (2, 0)):
            success, _, _, duplicates = transfer(self.payload+b'\0', 356, [-14], erase_ack=lost)
            self.assertTrue(success)
            self.assertEqual(duplicates, 1)

    def test_failure_is_bounded(self):
        success, _, log, _ = transfer(self.payload, 67451, [-14], asymmetric=-50)
        self.assertFalse(success)
        self.assertEqual(len(log), 3)

    def test_out_of_order_and_wrap(self):
        machine = Receiver()
        def send(seq, payload):
            return machine.listen(from_audio(to_audio(wave(pack(seq, payload), 0))))
        self.assertIsNone(send(0, self.payload))
        self.assertIsNotNone(send(65535, b'FL01\0\x18RX-STN   TX-STN   '))
        self.assertIsNone(send(1, self.payload))
        self.assertIsNotNone(send(0, self.payload))
        self.assertIsNone(send(1, self.payload))
        self.assertEqual(machine.received, self.payload)

    def test_control_uses_feedback(self):
        c = Controller()
        self.assertEqual(c.level, 5)
        c.feedback(-8)
        self.assertEqual(c.level, 0)
        c.feedback(None)
        self.assertEqual(c.level, 2)
        c.feedback(-24)
        self.assertEqual(c.level, 5)


if __name__ == "__main__":
    unittest.main()
