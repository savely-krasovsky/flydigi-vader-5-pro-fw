"""Use only symbol offsets to place complete compiler input sections."""

import unittest

from tools.layout import Range, module_address


class LayoutTests(unittest.TestCase):
    def test_intact_module(self):
        slots = [(0, Range(100, 140, "body", "open")), (30, Range(140, 144, "one", "open")),
                 (34, Range(144, 148, "two", "open"))]
        self.assertEqual(module_address(slots, 38, 2), 110)
        self.assertEqual(module_address(slots, 38, 4), 100)
        self.assertEqual(module_address(slots, 40, 2), 100)
        self.assertIsNone(module_address(slots, 50, 2))

    def test_tie_prefers_first(self):
        slots = [(0, Range(100, 140, "first", "open")), (30, Range(140, 150, "next", "open"))]
        self.assertEqual(module_address(slots, 40, 2), 100)
