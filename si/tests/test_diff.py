"""Keep component probes out of the standalone comparison report."""

import hashlib
import json
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

import diff


class ExecutionReportTests(unittest.TestCase):
    def setUp(self):
        scratch = TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.directory = Path(scratch.name)
        self.application = self.directory / "application.elf"
        self.layout = self.directory / "layout.elf"
        self.component = self.directory / "component.elf"
        for path in (self.application, self.layout, self.component):
            path.write_bytes(path.name.encode())
        self.report = self.directory / "application-execution.json"
        self.enterContext(patch.object(diff, "reference", return_value=b"reference"))
        self.enterContext(patch.object(diff, "Machine"))
        self.enterContext(patch.object(diff, "parallel_slots", return_value=set()))
        self.enterContext(patch.object(diff, "print"))
        self.enterContext(patch.object(diff, "reviewed_ranges", return_value=[("guard", 4, 2)]))
        self.enterContext(patch.object(diff, "survey", return_value=({"Test": set(range(6))}, 3, 0)))

    def test_only_public_calls_contribute_to_standalone_coverage(self):
        def count(probes, app, jobs):
            for check, elf in probes:
                if check in diff.GAMEPAD_STAGES:
                    self.assertEqual(elf, self.component)
                    yield {"stage": 2}, {2, 3}
                else:
                    self.assertEqual(elf, expected)
                    yield {"entry": 1}, {0, 1}

        with patch.object(diff, "compare_all", count):
            expected = self.layout
            diff.run(self.layout, None, component=self.component, sdk=True)
            expected = self.application
            diff.run(self.application, None, sdk=True)

        placed = json.loads((self.directory / "execution.json").read_text())
        standalone = json.loads(self.report.read_text())
        stages = {f"{c.__module__}.{c.__name__}" for c in diff.GAMEPAD_STAGES}
        self.assertEqual(set(placed["groups"]) - stages, set(standalone["groups"]))
        self.assertEqual(placed["gamepad_stage_cases"], 2 * len(stages))
        self.assertEqual(standalone["gamepad_stage_cases"], 0)
        self.assertEqual(placed["cases"] - placed["gamepad_stage_cases"], standalone["cases"])
        self.assertEqual(placed["instruction_bytes"], 4)
        self.assertEqual(standalone["instruction_bytes"], 2)
        self.assertEqual(standalone["elf_sha256"], hashlib.sha256(self.application.read_bytes()).hexdigest())
        self.assertNotIn("component", standalone)
        self.assertEqual(standalone["mapped_bytes"], 6)
        self.assertEqual(standalone["areas"]["Test"]["unvisited_ranges"], [[2, 6]])

        self.assertEqual(standalone["execution_limits"]["reviewed_bytes"], 2)
        self.assertEqual(standalone["execution_limits"]["other_ranges"], [[2, 4]])
        self.assertEqual(standalone["isolated_tws_queue"]["additional_bytes"], 0)

    def test_isolated_queue_counts_only_its_unique_bytes_including_parallel_slots(self):
        def results(probes, app, jobs):
            for check, elf in probes:
                if check in diff.TWS_QUEUE_TESTS:
                    yield {"queue": 3}, {0, 1, 2, 3}
                else:
                    yield {"entry": 1}, {0, 1}

        def paired(cpu, seen):
            return {4, 5} if 2 in seen else set()

        with patch.object(diff, "compare_all", results), patch.object(diff, "parallel_slots", paired):
            diff.run(self.application, None, sdk=True)
        report = json.loads(self.report.read_text())
        self.assertEqual(report["instruction_bytes"], 6)
        self.assertEqual(report["execution_limits"]["reviewed_bytes"], 0)
        self.assertEqual(report["execution_limits"]["reasons"]["guard"]["observed"], [[4, 6]])
        queue = report["isolated_tws_queue"]
        self.assertEqual(queue["cases"], 3 * len(diff.TWS_QUEUE_TESTS))
        self.assertEqual(queue["instruction_bytes_without_queue"], 2)
        self.assertEqual(queue["additional_bytes"], 4)
        self.assertEqual(queue["ranges"], [[2, 6]])

    def test_changing_input_invalidates_previous_report(self):
        self.report.write_text("old result")

        def replace(probes, app, jobs):
            self.application.write_bytes(b"new build")
            return [({"entry": 1}, {0, 1}) for _ in probes]

        with patch.object(diff, "compare_all", replace), self.assertRaisesRegex(RuntimeError, "changed"):
            diff.run(self.application, None, sdk=True)
        self.assertFalse(self.report.exists())

    def test_incompatible_links(self):
        with self.assertRaises(ValueError):
            diff.run(self.layout, None, sdk=True)
        with self.assertRaises(ValueError):
            diff.run(self.application, None, component=self.component, sdk=True)
        with self.assertRaises(ValueError):
            diff.run(self.application, None, sdk=False)
