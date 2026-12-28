"""The images that the tests run, which the Makefile names in the environment."""

import os
from pathlib import Path

import pytest

from addresses import image
from machine import Machine, reference


def environment(name):
    if name not in os.environ:
        pytest.skip(f"needs {name}")
    return Path(os.environ[name])


def has_sdk(elf):
    """Whether an image has the BR23 libraries, which supply E1."""
    return "function_E1" in image(elf).symbols


@pytest.fixture(scope="session")
def tested():
    """The ELF under test."""
    return environment("SI_ELF")


@pytest.fixture
def elf(request, tested):
    """The ELF under test, or component.elf for a stage that only it has."""
    if request.node.get_closest_marker("sdk") and not has_sdk(tested):
        pytest.skip("needs the BR23 libraries")
    if request.node.get_closest_marker("stage"):
        return environment("SI_COMPONENT_ELF")
    if request.node.get_closest_marker("component") and tested.name != "component.elf":
        pytest.skip("needs component.elf")
    return tested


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
def binary(tested):
    """The flat file made from the ELF under test."""
    return tested.with_suffix(".bin")
