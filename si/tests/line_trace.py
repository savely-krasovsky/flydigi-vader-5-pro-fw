"""Record the instructions of the image under test that the tests execute.

A Machine traces only the factory image unless a test asks for more. With
--lines every Machine of the image under test traces too, and the run leaves
the addresses in a file. lines.py then says which lines of the sources those
instructions come from.
"""

import json

import pytest

from machine import FLASH, Machine
from trace_slots import following_slots


def instruction_addresses(machine):
    """A second slot can have a different DWARF line from the first."""
    for pc in machine.visited:
        yield pc
        limit = machine.flash_code_end if pc >= FLASH else machine.ram_size
        if pc < limit:
            kind, size = machine.cpu.decode(pc)
            for slot, _ in following_slots(machine.cpu, pc, kind, size, limit):
                yield slot


class Record:
    """Collect the addresses where pytest reports them, also from its workers."""

    def __init__(self, path):
        self.path = path
        self.visited = set()
        # Every Machine of the image under test that the test in progress or
        # its fixtures made. Keeping them here also holds one that the test
        # gave up.
        self.machines = []
        start = Machine.__init__

        def started(machine, *args, **options):
            start(machine, *args, **options)
            if not machine.factory:
                machine.tracing = True
                self.machines.append(machine)

        Machine.__init__ = started

    @pytest.hookimpl(wrapper=True)
    def pytest_pyfunc_call(self, pyfuncitem):
        try:
            return (yield)
        finally:
            visited = set().union(*(instruction_addresses(m) for m in self.machines))
            self.machines.clear()
            pyfuncitem.user_properties.append(("lines", sorted(visited)))

    def pytest_runtest_logreport(self, report):
        for name, value in report.user_properties if report.when == "call" else ():
            if name == "lines":
                self.visited.update(value)

    def pytest_sessionfinish(self, session):
        # The worker processes only run the tests.
        if not hasattr(session.config, "workerinput"):
            self.path.write_text(json.dumps(sorted(self.visited)))
