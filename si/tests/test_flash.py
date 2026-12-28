"""Check the flash-off path without a factory binary."""

from addresses import at
from flash import CLOCK, DIVIDER, Flash, PORT_D, ROUTE, SFC, Standby
from sleep import PMU_CONTROL


def test_flash_pins(elf):
    for route in range(4):
        si = Flash(elf=elf)
        si.regs[ROUTE] = route << 16
        pins = {PORT_D + i * 4: i + 0x30 for i in range(7)}
        si.regs.update(pins)
        si.call("sfc_suspend")
        assert si.regs[SFC] & 1 == 0
        assert si.regs[PORT_D] == (0x30 if route else 0x3F)
        # Resume runs inside the standby sequence. Verify a full cycle
        # with the same initial pin values and flash route.
        si = Standby(elf=elf)
        si.regs[ROUTE] = route << 16
        si.regs.update(pins)
        si.p33.regs[0x35] = 1
        si.pmu_delay = 2
        si.call("standby_enter")
        assert si.regs[SFC] & 1 == 1
        assert {a: si.regs[a] for a in pins} == pins


def test_serial_divider(elf):
    si = Flash(elf=elf)
    for name in ("sfc_set_rate", "sfc_suspend", "flash_cache_configure", "standby_enter"):
        assert si.symbols[name] < 0x30000, name
    si.cache_delay, si.busy_delay = 1, 2
    si.call("sfc_set_rate", 4)
    assert si.regs[SFC + 4] == 4
    assert si.regs[SFC] == 1
    assert si.cache_delay + si.busy_delay == 0


def test_standby(elf):
    si = Standby(elf=elf)
    si.regs[DIVIDER] = 0x1312
    si.regs[PMU_CONTROL] = 0x40
    si.write(at("power", "delay_scale"), "B", 4)
    si.p33.regs[6] = 5
    si.call("regulator_suspend")
    assert si.regs[DIVIDER] == 0
    si.p33.regs[6] = 0xF8
    si.p33.regs[0x35] = 1
    si.pmu_delay = 3
    si.call("standby_enter")
    assert si.p33.regs[6] == 0xFD
    assert si.pmu_delay == 0
    assert si.read(at("power", "reset_on_wake"), "B") == (1,)
    assert si.regs[SFC] & 1 == 1
    si.call("regulator_resume")
    assert si.regs[DIVIDER] == 0x1312
    assert si.regs[CLOCK] & 0x100
