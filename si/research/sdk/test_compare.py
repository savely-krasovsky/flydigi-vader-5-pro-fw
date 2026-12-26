"""Reject opcode changes, ambiguous locations and unsupported relocations."""

import unittest

from compare import address, consistency, extent, locate, reference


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

    def test_flash_ram_boundary(self):
        self.assertEqual(address(0), 0x1e000c0)
        self.assertEqual(address(0x2f1c6), 0x1e2f286)
        self.assertEqual(address(0x2f1c8), 0)
        self.assertEqual(address(0x2f208), 0x40)

    def test_relative_and_absolute_operands(self):
        call = bytes.fromhex("80ea0300")
        back = bytes.fromhex("ffeaedff")
        load = bytes.fromhex("c4ffe0a00000")
        self.assertEqual(reference(call, 0x1fffffc, 0, 2, 0), 6)
        self.assertEqual(reference(back, 0x1e20000, 0, 2, 0), 0x1e1ffde)
        self.assertEqual(reference(load, 0x1e20000, 0, 5, 0xee0), 0x9200)

    def test_symbol_constraints(self):
        rows = [dict(name="a", symbol=1, app_offset=0, references=[dict(symbol=2, base=0x40)]),
                dict(name="b", symbol=2, app_offset=0x2f208, references=[])]
        self.assertEqual(consistency(rows), {})
        rows[0]["references"][0]["base"] = 0x42
        self.assertEqual(consistency(rows), {2: {"0x40": ["b"], "0x42": ["a"]}})

    def test_no_double_count(self):
        rows = [dict(app_offset=n, size=16) for n in (2, 2, 10, 100)]
        self.assertEqual(extent(rows), 40)


if __name__ == "__main__":
    unittest.main()
