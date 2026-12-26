"""Reject opcode changes, ambiguous locations and unsupported relocations."""

import unittest

from compare import extent, locate


class CandidateTests(unittest.TestCase):
    def test_unique_aligned(self):
        body = bytes(range(16))
        self.assertEqual(locate(b"\0\0" + body, body, []), 2)
        self.assertIsNone(locate(b"\0" + body, body, []))
        self.assertIsNone(locate(body*2, body, []))
        self.assertIsNone(locate(body[:8], body[:8], []))

    def test_relocated_bits_only(self):
        head = bytes(range(16))
        body = head + bytes.fromhex("80ea0000 c5ff00000000")
        linked = head + bytes.fromhex("bfea1234 c5ff567890ab")
        fields = [(16, 2), (20, 5)]
        self.assertEqual(locate(linked, body, fields), 0)
        self.assertIsNone(locate(linked, body, []))
        for index, bit in ((16, 64), (17, 1), (20, 1), (21, 1)):
            changed = bytearray(linked)
            changed[index] ^= bit
            self.assertIsNone(locate(changed, body, fields))

    def test_invalid_fields(self):
        body = bytes(range(32))
        for fields in ([(0, 99)], [(30, 2)], [(3, 2)], [(4, 5), (8, 2)]):
            self.assertIsNone(locate(body, body, fields))

    def test_no_double_count(self):
        rows = [dict(app_offset=n, size=16) for n in (2, 2, 10, 100)]
        self.assertEqual(extent(rows), 40)


if __name__ == "__main__":
    unittest.main()
