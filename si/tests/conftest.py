"""The images that the tests run, which the Makefile names in the environment."""

import os
from pathlib import Path

import pytest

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
