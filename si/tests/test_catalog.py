"""The linker consumes direct members in the order reported by PI32v2 Clang."""

import unittest

from tools.catalog import members, render


RECORD = """         0 | Outer
         0 |   uint8_t [2] tag
         2 |   Inner record
         2 |     uint16_t tag
         4 |   void (*[3])(int) callbacks
           | [sizeof=16, align=4]
"""


class CatalogTests(unittest.TestCase):
    def test_direct_members(self):
        other = RECORD.replace("Outer", "Other")
        self.assertEqual(members(other + RECORD + other, "Outer"), ["tag", "record", "callbacks"])

    def test_reject_partial_layout(self):
        for records in ("", RECORD.split("[sizeof=")[0], RECORD.replace("callbacks", "tag"),
                        RECORD.replace("Inner record", "???")):
            with self.subTest(records=records), self.assertRaises(ValueError):
                members(records, "Outer")

    def test_nested_reports_follow_firmware_members(self):
        firmware = RECORD.replace("Outer", "FirmwareCatalog").replace("callbacks", "reports")
        reports = """         0 | ReportCatalog
         0 |   uint8_t [8] response
           | [sizeof=8, align=1]
"""
        self.assertEqual(render(reports + firmware, []).splitlines(), [
            "    *(.rodata.tag)", "    *(.rodata.record)",
            "    report_catalog = .;", "    *(.rodata.response)",
        ])
        with self.assertRaisesRegex(ValueError, "same input section"):
            render(reports.replace("response", "tag") + firmware, [])
        with self.assertRaisesRegex(ValueError, "must end"):
            render(reports + firmware.replace("reports", "later"), [])
