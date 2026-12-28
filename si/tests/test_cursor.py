"""Check the PI32v2 argument cursor transformation independently of code layout."""

import pytest

from tools.cursor import local_cursor

ADDRESS = "getelementptr inbounds %struct.LinkEvent, %struct.LinkEvent* %2, i32 0, i32 1"
ASSIGNMENT = f"  %6 = {ADDRESS}, !dbg !13\n"
USE = "  %14 = va_arg i8** %6, i32, !dbg !32\n"


def test_address_is_repeated_at_the_read():
    before = ASSIGNMENT + "  %7 = bitcast i8** %6 to i8*\n"
    other = "  %24 = va_arg i8** %60, i32\n"
    expected = (f"  %event.cursor = {ADDRESS}, !dbg !13\n"
                "  %14 = va_arg i8** %event.cursor, i32, !dbg !32\n")
    assert local_cursor(before + USE + other) == before + expected + other


def test_reject_unexpected_record_or_cursor_use(subtests):
    for ir in (ASSIGNMENT, USE, ASSIGNMENT + 2 * USE,
               2 * ASSIGNMENT + USE,
               ASSIGNMENT + USE.replace("%6,", "%60,"),
               ASSIGNMENT.replace("i32 1,", "i32 2,") + USE):
        with subtests.test(ir=ir), pytest.raises(ValueError):
            local_cursor(ir)
