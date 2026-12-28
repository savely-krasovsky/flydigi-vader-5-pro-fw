"""The linker consumes direct members in the order reported by PI32v2 Clang."""

import pytest

from tools.catalog import members, render

RECORD = """         0 | Outer
         0 |   uint8_t [2] tag
         2 |   Inner record
         2 |     uint16_t tag
         4 |   void (*[3])(int) callbacks
           | [sizeof=16, align=4]
"""


def test_direct_members():
    other = RECORD.replace("Outer", "Other")
    assert members(other + RECORD + other, "Outer") == ["tag", "record", "callbacks"]


def test_reject_partial_layout(subtests):
    for records in ("", RECORD.split("[sizeof=")[0], RECORD.replace("callbacks", "tag"),
                    RECORD.replace("Inner record", "???")):
        with subtests.test(records=records), pytest.raises(ValueError):
            members(records, "Outer")


def test_nested_reports_follow_firmware_members():
    firmware = RECORD.replace("Outer", "FirmwareCatalog").replace("callbacks", "reports")
    reports = """         0 | ReportCatalog
         0 |   uint8_t [8] response
           | [sizeof=8, align=1]
"""
    assert render(reports + firmware).splitlines() == [
        "    *(.rodata.tag)", "    *(.rodata.record)",
        "    report_catalog = .;", "    *(.rodata.response)",
    ]
    with pytest.raises(ValueError, match="same input section"):
        render(reports.replace("response", "tag") + firmware)
    with pytest.raises(ValueError, match="must end"):
        render(reports + firmware.replace("reports", "later"))
