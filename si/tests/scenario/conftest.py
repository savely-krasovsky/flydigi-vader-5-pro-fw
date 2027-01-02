"""Leave the factory instructions that each scenario reaches for the report.

A scenario builds its own emulators, often several of the factory image. Each
of them that the test made counts, also one that the test gave up.
"""

import pytest

from machine import Machine
from trace_slots import byte_ranges


@pytest.hookimpl(wrapper=True)
def pytest_pyfunc_call(pyfuncitem):
    factory, start = [], Machine.__init__

    def started(machine, *args, **options):
        start(machine, *args, **options)
        if machine.factory:
            factory.append(machine)

    Machine.__init__ = started
    try:
        result = yield
    finally:
        Machine.__init__ = start
    offsets = set().union(*(machine.coverage() for machine in factory))
    pyfuncitem.user_properties.append(("comparison", dict(
        group=f"{pyfuncitem.module.__name__}.{pyfuncitem.name}", cases=1,
        ranges=byte_ranges(offsets))))
    return result
