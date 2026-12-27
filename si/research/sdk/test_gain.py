"""Test the AGC evidence reader without a firmware image or SDK."""

import unittest

from gain import probe


def setup(offsets):
    rows = ", ".join(f"i64 {i}" for i in range(-1, 63))
    writes = "\n".join(f"  store volatile i32 {i}, i32* inttoptr (i32 {100+i} to i32*)"
                       for i in offsets)
    return f"@agc_tlb = constant [64 x i64] [{rows}]\ndefine void @btagc_init() {{\n{writes}\n}}"


class GainTests(unittest.TestCase):
    def test_words(self):
        data, values = probe(setup([24, 0, 4, 8, 12, 16]), 100)
        self.assertEqual(values, [0, 4, 8, 12])
        self.assertEqual(len(data), 512)
        self.assertEqual(data[:16], b"\xff"*8 + bytes(8))
        self.assertEqual(data[-8:], (62).to_bytes(8, "little"))

    def test_incomplete(self):
        self.assertIsNone(probe("", 100))
        with self.assertRaises(ValueError):
            probe(setup([0, 8, 12]), 100)
        with self.assertRaises(ValueError):
            probe(setup([0, 4, 8, 12]).replace("i64 -1, ", ""), 100)


if __name__ == "__main__":
    unittest.main()
