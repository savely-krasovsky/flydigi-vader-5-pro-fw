"""Count each factory instruction byte that the comparisons reach once."""

import hashlib
import json
import os
from pathlib import Path
from typing import NamedTuple

from execution_limits import classify, reviewed_ranges
from factory_code import coverage_by_area, survey
from machine import Machine, reference
from trace_slots import byte_ranges, parallel_slots


# Factory code that no comparison reaches and execution_limits.py does not explain.
# docs/coverage.md accounts for it. Lower this when a new test reaches more.
UNEXPLAINED_BYTES = 1870


class Comparison(NamedTuple):
    """What one test found. The TWS tests supply a queue at the fixed
    address of the missing peer, so what only they reach is counted apart."""

    group: str
    cases: int
    ranges: list
    tws_queue: bool = False


def digest(data):
    return hashlib.sha256(data).hexdigest()


def summarize(elf, app, comparisons):
    """What the comparisons reach, and what none of them can."""
    groups = {comparison.group: comparison.cases for comparison in comparisons}
    if len(groups) != len(comparisons):
        raise ValueError("Two comparisons have the same name")
    visited, queue = set(), set()
    for comparison in comparisons:
        reached = queue if comparison.tws_queue else visited
        for start, end in comparison.ranges:
            reached.update(range(start, end))
    cpu = Machine(app=app).cpu
    without_queue = visited | parallel_slots(cpu, visited)
    visited |= queue
    # A trace has the address of the first slot of a parallel pair only.
    extra = parallel_slots(cpu, visited)
    reached = visited | extra
    if not without_queue <= reached:
        raise ValueError("Inconsistent TWS queue coverage")
    isolated = {c.group: c.cases for c in comparisons if c.tws_queue}
    summary = dict(elf=elf.name, elf_sha256=digest(elf.read_bytes()),
                   reference_sha256=digest(app), groups=groups,
                   application_bytes=len(app), cases=sum(groups.values()),
                   instruction_bytes=len(reached),
                   pc_bytes=len(visited), parallel_bytes=len(extra),
                   parallel_ranges=byte_ranges(extra), ranges=byte_ranges(reached))
    summary["isolated_tws_queue"] = dict(
        groups=isolated, cases=sum(isolated.values()),
        additional_bytes=len(reached - without_queue), ranges=byte_ranges(reached - without_queue),
        instruction_bytes_without_queue=len(without_queue))
    areas, _, _ = survey(app)
    code = set().union(*areas.values())
    summary.update(areas=coverage_by_area(areas, reached, extra), mapped_bytes=len(code),
                   execution_limits=classify(code, reached, reviewed_ranges(cpu)))
    return summary


class Run:
    """One run of the complete suite and its report. The previous report goes
    first, so that a run which fails leaves none."""

    def __init__(self, elf, app):
        self.elf, self.app = elf, app
        self.report = elf.with_name("execution.json")
        self.report.unlink(missing_ok=True)
        self.image = digest(elf.read_bytes())

    @classmethod
    def from_environment(cls):
        return cls(Path(os.environ["SI_ELF"]),
                   reference(Path(os.environ["SI_REFERENCE_ELF"]).with_suffix(".bin")))

    def write(self, comparisons, write_line=print):
        if digest(self.elf.read_bytes()) != self.image:
            raise RuntimeError(f"{self.elf} changed during the comparison")
        summary = summarize(self.elf, self.app, comparisons)
        self.report.write_text(json.dumps(summary, indent=2) + "\n")
        reached, size = summary["instruction_bytes"], len(self.app)
        write_line(f"{reached}/{size} factory instruction bytes reached ({reached / size:.2%} of "
                   f"the application)")
        mapped, limits = summary["mapped_bytes"], summary["execution_limits"]
        write_line(f"{reached}/{mapped} of its code ({reached / mapped:.2%}). Not reached: "
                   f"{limits['reviewed_bytes']} bytes in documented paths, "
                   f"{limits['other_bytes']} elsewhere")
        if limits["other_bytes"] > UNEXPLAINED_BYTES:
            raise RuntimeError(f"The comparisons used to miss only {UNEXPLAINED_BYTES} bytes")
