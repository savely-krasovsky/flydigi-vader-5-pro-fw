"""What the test files share. The image under test is the one that
F5_MAIN_ELF names, which make sets; without it, the one a build in main/
leaves in out/."""
import os
import sys
from pathlib import Path

import pytest

os.environ.setdefault("F5_MAIN_ELF", str(Path(__file__).resolve().parents[1] / "out/main.elf"))

from elf import image_path  # noqa: E402, reads the variable set above
from test_command import Firmware  # noqa: E402

if not __debug__:
    raise RuntimeError("assertions required")


@pytest.fixture(scope="session")
def elf():
    """The linked image."""
    return image_path().read_bytes()


@pytest.fixture(scope="session")
def image():
    """The image as it is flashed."""
    return image_path().with_suffix(".bin").read_bytes()


@pytest.fixture
def fw(elf):
    """The image in an emulator of its own, as it is before main() runs."""
    return Firmware(elf)


def pytest_terminal_summary(terminalreporter):
    preemption = sys.modules.get("test_preemption")
    if preemption and preemption.totals["sweeps"]:
        terminalreporter.write_line(preemption.summary())
