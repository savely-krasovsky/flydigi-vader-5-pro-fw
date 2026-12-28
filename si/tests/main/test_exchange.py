"""Connect the SI to an emulated Main through the SPI registers of both."""

import pytest

from interop import check, check_scheduled_exchange


def test_exchange(main, elf):
    check(main, elf)


@pytest.mark.parametrize("cold", [False, True])
def test_scheduled_exchange(main, elf, cold):
    if elf.name != "application.elf":
        pytest.skip("needs the reset code of application.elf")
    check_scheduled_exchange(main, elf, cold=cold)
