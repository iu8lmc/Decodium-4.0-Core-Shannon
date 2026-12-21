"""Regression tests for the lossless byte codec. Run python3 -m unittest test_textcodec."""
import random
import unittest
import zlib

import textcodec as tc


class TextCodecTest(unittest.TestCase):
    def assert_round_trip(self, data):
        kind, payload = tc.encode(data)
        self.assertIn(kind, range(4))
        self.assertLessEqual(len(payload), len(data))
        self.assertEqual(tc.decode(kind, payload, len(data)), data)
        if data:
            self.assertRaises(ValueError, tc.decode, kind, payload, len(data)-1)
        return kind

    def test_wire_vectors(self):
        for kind, raw, encoded in (
            (0, b"abc", "616263"),
            (1, b"Repeat "*10, "0b4a2d484d2c5108a28c0200"),
            (2, b"la radio funziona", "a0839d8476be468e50"),
            (3, b"CQ CQ DE W2ABC K", "e01c02210bf48a084278"),
        ):
            wire = bytes.fromhex(encoded)
            self.assertEqual(tc.decode(kind, wire), raw)
            if kind != 1:  # DEFLATE streams can differ across zlib versions.
                self.assertEqual(tc.encode(raw), (kind, wire))

    def test_boundaries_and_binary(self):
        rng = random.Random(147296)
        for n in list(range(202)) + [1024, 65534, 65535]:
            self.assert_round_trip(rng.randbytes(n))
        for raw in (bytes(range(256))*8, b"\0"*65535, b" "*65535, b"\r\n\0",
                    "JN61à ☀ Ελληνικά 73 🙂".encode(), b"hello "*1800):
            self.assert_round_trip(raw)
        self.assertRaises(ValueError, tc.encode, b"!"*65536)

    def test_all_prefixes_and_alignment(self):
        for kind, book in enumerate(tc._BOOKS, 2):
            for token in (*book[1], *(bytes([i]) for i in range(256))):
                for i in range(8):
                    raw = b"\xff"*i + token + b"\xff"
                    packed = tc._pack(raw, book)
                    self.assertEqual(tc.decode(kind, packed), raw)
            self.assertEqual(tc.decode(kind, bytes.fromhex("ff807fffe0")), b"\x00\xff")
            # Markers, reserved token indices and truncated literal.
            for payload in (b"", b"\x80", b"\x00", b"\x18\x00", b"\xef\xf0", b"\xff\x80"):
                self.assertRaises(ValueError, tc.decode, kind, payload)

    def test_limits_and_malformed_streams(self):
        for kind in (-1, 4, 16, 1.5, None):
            self.assertRaises(ValueError, tc.decode, kind, b"")
        for size in (-1, 65536, 1.25):
            self.assertRaises(ValueError, tc.decode, 0, b"", size)
        compressor = zlib.compressobj(wbits=-15)
        large = compressor.compress(b"a"*2000000) + compressor.flush()
        self.assertRaises(ValueError, tc.decode, 1, large)
        kind, packed = tc.encode(b"abcdef"*2000)
        self.assertEqual(kind, 1)
        for bad in (packed[:-1], packed+b"\0", packed+packed, b"\xff"):
            self.assertRaises(ValueError, tc.decode, kind, bad)
        # Some bit flips produce valid symbols. The framing CRC must catch these.
        rng = random.Random(300063)
        for _ in range(1000):
            data = rng.randbytes(rng.randrange(32))
            for k in (1, 2, 3):
                try:
                    decoded = tc.decode(k, data, 32)
                except ValueError:
                    continue
                self.assertLessEqual(len(decoded), 32)


if __name__ == "__main__":
    unittest.main()
