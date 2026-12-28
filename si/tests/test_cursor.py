"""Check the PI32v2 argument cursor transformation independently of code layout."""

import unittest

from tools.cursor import local_cursor


class CursorTests(unittest.TestCase):
    address = "getelementptr inbounds %struct.LinkEvent, %struct.LinkEvent* %2, i32 0, i32 1"
    assignment = f"  %6 = {address}, !dbg !13\n"
    use = "  %14 = va_arg i8** %6, i32, !dbg !32\n"

    def test_address_is_repeated_at_the_read(self):
        before = self.assignment + "  %7 = bitcast i8** %6 to i8*\n"
        other = "  %24 = va_arg i8** %60, i32\n"
        self.assertEqual(local_cursor(before + self.use + other),
                         before + f"  %event.cursor = {self.address}, !dbg !13\n"
                         "  %14 = va_arg i8** %event.cursor, i32, !dbg !32\n" + other)

    def test_reject_unexpected_record_or_cursor_use(self):
        for ir in (self.assignment, self.use, self.assignment + 2 * self.use,
                   2 * self.assignment + self.use,
                   self.assignment + self.use.replace("%6,", "%60,"),
                   self.assignment.replace("i32 1,", "i32 2,") + self.use):
            with self.subTest(ir=ir), self.assertRaises(ValueError):
                local_cursor(ir)
