"""The images that the tests run, which the Makefile names in the environment,
and the report of what the comparisons with the factory image reach.

A comparison of functions and a scenario each leave the factory instruction
bytes that they executed. With --execution the run writes them to a report
beside the ELF, see diff/execution.py. With --lines it writes the addresses
that the image under test executed, see line_trace.py.
"""

import os
from pathlib import Path

import pytest

import line_trace
from execution import Comparison, Run
from machine import Machine, reference


def environment(name):
    if name not in os.environ:
        pytest.skip(f"needs {name}")
    return Path(os.environ[name])


@pytest.fixture(scope="session")
def elf():
    """The ELF under test."""
    return environment("SI_ELF")


@pytest.fixture
def si(elf):
    """The ELF under test in an emulator of its own."""
    return Machine(elf=elf)


@pytest.fixture(scope="session")
def app():
    """The factory application, which lies beside its ELF."""
    return reference(environment("SI_REFERENCE_ELF").with_suffix(".bin"))


@pytest.fixture(scope="session")
def main():
    """The ELF of Main."""
    return environment("F5_MAIN_ELF")


@pytest.fixture
def binary(elf):
    """The flat file made from the ELF under test."""
    return elf.with_suffix(".bin")


def pytest_addoption(parser):
    parser.addoption("--execution", action="store_true",
                     help="write the coverage report, which needs the complete suite")
    parser.addoption("--lines", type=Path, metavar="FILE",
                     help="write the executed addresses of the image under test")


def pytest_configure(config):
    config.pluginmanager.register(Report(config), "execution-report")
    if config.getoption("lines"):
        config.pluginmanager.register(line_trace.Record(config.getoption("lines")), "line-record")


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
        if not self.comparisons:
            return
        cases = sum(comparison.cases for comparison in self.comparisons)
        terminalreporter.write_line(f"{cases} cases agree")
        failed = terminalreporter.stats.get("failed") or terminalreporter.stats.get("error")
        if self.run is not None and not failed:
            self.run.write(self.comparisons, terminalreporter.write_line)
