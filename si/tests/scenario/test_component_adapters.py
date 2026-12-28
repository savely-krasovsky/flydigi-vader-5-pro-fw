"""Call the BR23 libraries through the adapters that component.elf exports."""

import pytest

from test_diff_bluetooth import test_classic as compare_classic, test_pairing as compare_pairing

pytestmark = [pytest.mark.component, pytest.mark.sdk]


@pytest.mark.parametrize("compare", [compare_pairing, compare_classic])
def test_adapters(elf, app, compare):
    compare(elf, app, adapters=True)
