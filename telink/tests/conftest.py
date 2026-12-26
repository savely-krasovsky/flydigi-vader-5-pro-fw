"""What the test files share. The image under test is the one that F5_TARGET
and OUT name, as match.py reads them; make sets both."""

import hashlib

import pytest

from match import ELF, TARGET
from tc32 import firmware


def pytest_report_header():
    data = ELF.with_suffix(".bin").read_bytes()
    return f"{TARGET}: {len(data)} bytes, SHA-256 {hashlib.sha256(data).hexdigest()}"


@pytest.fixture(scope="session")
def raw():
    """The image as it is flashed."""
    return firmware()
