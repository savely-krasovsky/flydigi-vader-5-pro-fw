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


class Comparison(NamedTuple):
    """What one test found. The stages run in component.elf instead of the
    image under test. The TWS tests supply a queue at the fixed address of the
    missing peer, so what only they reach is counted apart."""

    group: str
    cases: int
    ranges: list
    stage: bool = False
    tws_queue: bool = False


def digest(data):
    return hashlib.sha256(data).hexdigest()


def summarize(elf, app, comparisons, *, component=None):
    """The report for one image. Without component.elf it is the linked
    application, whose report also says what no comparison can reach."""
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
    stages = {c.group: c.cases for c in comparisons if c.stage}
    summary = dict(elf=elf.name, elf_sha256=digest(elf.read_bytes()),
                   ordered_ram=os.getenv("SI_RAM_ORDER") == "1",
                   reference_sha256=digest(app), groups=groups,
                   application_bytes=len(app), cases=sum(groups.values()),
                   stages=stages, gamepad_stage_cases=sum(stages.values()),
                   instruction_bytes=len(reached),
                   pc_bytes=len(visited), parallel_bytes=len(extra),
                   parallel_ranges=byte_ranges(extra), ranges=byte_ranges(reached))
    summary["isolated_tws_queue"] = dict(
        groups=isolated, cases=sum(isolated.values()),
        additional_bytes=len(reached - without_queue), ranges=byte_ranges(reached - without_queue),
        instruction_bytes_without_queue=len(without_queue))
    if component is not None:
        summary.update(component=component.name, component_sha256=digest(component.read_bytes()))
        return summary
    areas, _, _ = survey(app)
    code = set().union(*areas.values())
    summary.update(areas=coverage_by_area(areas, reached, extra), mapped_bytes=len(code),
                   execution_limits=classify(code, reached, reviewed_ranges(cpu)))
    return summary


class Run:
    """One run of the complete suite and its report. The previous report goes
    first, so that a run which fails leaves none."""

    def __init__(self, elf, app, component=None):
        self.elf, self.app, self.component = elf, app, component
        name = "application-execution.json" if component is None else "execution.json"
        self.report = elf.with_name(name)
        self.report.unlink(missing_ok=True)
        self.images = self.digests()

    @classmethod
    def from_environment(cls):
        component = os.environ.get("SI_COMPONENT_ELF")
        return cls(Path(os.environ["SI_ELF"]),
                   reference(Path(os.environ["SI_REFERENCE_ELF"]).with_suffix(".bin")),
                   component and Path(component))

    def digests(self):
        return [digest(path.read_bytes()) for path in (self.elf, self.component) if path]

    def write(self, comparisons, write_line=print):
        if self.digests() != self.images:
            raise RuntimeError(f"{self.elf} changed during the comparison")
        summary = summarize(self.elf, self.app, comparisons, component=self.component)
        self.report.write_text(json.dumps(summary, indent=2) + "\n")
        reached, size = summary["instruction_bytes"], len(self.app)
        write_line(f"{reached}/{size} factory instruction bytes reached ({reached / size:.2%} of "
                   f"the application)")
        if self.component is None:
            mapped, limits = summary["mapped_bytes"], summary["execution_limits"]
            write_line(f"{reached}/{mapped} of its code ({reached / mapped:.2%}). Not reached: "
                       f"{limits['reviewed_bytes']} bytes in documented paths, "
                       f"{limits['other_bytes']} elsewhere")
