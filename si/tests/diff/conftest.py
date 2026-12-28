"""Count the cases that agree and the factory instructions that they reach.

Every test here returns the number of cases of each kind and the offsets of
the instruction bytes that the factory image executed. With --execution the
run writes both to a report beside the ELF, see execution.py.
"""

import os

import pytest

from execution import Comparison, Run
from trace_slots import byte_ranges


def pytest_addoption(parser):
    parser.addoption("--execution", action="store_true",
                     help="write the coverage report, which needs the complete suite")


def pytest_configure(config):
    config.pluginmanager.register(Report(config), "execution-report")


@pytest.hookimpl(tryfirst=True)
def pytest_pyfunc_call(pyfuncitem):
    names = pyfuncitem._fixtureinfo.argnames
    counts, offsets = pyfuncitem.obj(**{name: pyfuncitem.funcargs[name] for name in names})
    module = pyfuncitem.module.__name__
    pyfuncitem.user_properties.append(("comparison", dict(
        group=f"{module}.{pyfuncitem.name}", cases=sum(counts.values()),
        ranges=byte_ranges(offsets),
        stage=pyfuncitem.get_closest_marker("stage") is not None,
        tws_queue=pyfuncitem.get_closest_marker("tws_queue") is not None)))
    return True


def pytest_collection_modifyitems(config, items):
    if "SI_COMPONENT_ELF" in os.environ:
        return
    # The linked application does not export the stages of the gamepad loop.
    stages = [item for item in items if item.get_closest_marker("stage")]
    config.hook.pytest_deselected(items=stages)
    items[:] = [item for item in items if item not in stages]


class Report:
    """Collect the results where pytest reports them, also from its workers."""

    def __init__(self, config):
        self.comparisons = []
        # The worker processes only run the tests.
        writes = config.getoption("execution") and not hasattr(config, "workerinput")
        self.run = Run.from_environment() if writes else None

    def pytest_runtest_logreport(self, report):
        for name, value in report.user_properties if report.when == "call" else ():
            if name == "comparison" and report.passed:
                self.comparisons.append(Comparison(**value))

    def pytest_terminal_summary(self, terminalreporter):
        cases = sum(comparison.cases for comparison in self.comparisons)
        terminalreporter.write_line(f"{cases} cases agree")
        failed = terminalreporter.stats.get("failed") or terminalreporter.stats.get("error")
        if self.run is not None and not failed:
            self.run.write(self.comparisons, terminalreporter.write_line)
