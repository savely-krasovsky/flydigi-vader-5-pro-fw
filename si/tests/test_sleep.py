"""Verify SI low-power votes and the installed tick callbacks."""

from addresses import at
from context import TIMER
from kernel import DEADLINE, SCHEDULER, seed_scheduler
from sleep import (IRQ_CLIENTS, PMU_CONTROL, SYSTEM, TIMERS, USB_IDLE, LowPower, Peripherals,
                   Sleep, peripheral_registers)


def test_tick_callbacks(elf):
    si = Sleep(elf=elf)
    ops = si.register()
    assert si.read(ops, "9I") == (0, si.symbols["sleep_timeout"], 0, si.symbols["tick_pause"],
                                  si.symbols["tick_resume"], 0, 0, 0, 0)
    seed_scheduler(si, (0,))
    si.write(SCHEDULER, "I", 2)
    si.write(DEADLINE, "I", 3)
    assert si.call("power_timeout", SYSTEM) == 0
    si.write(USB_IDLE, "I", 1)
    assert si.call("power_timeout", SYSTEM) == 30000
    si.call("power_suspend", SYSTEM, 30000)
    assert si.regs[TIMER] == 64
    si.call("__low_power_sys_resume", 29500)
    assert si.regs[TIMER] == 65
    assert si.call("power_timeout", SYSTEM) == 10000
    si.write(TIMERS, "I", 0x7000)
    assert si.call("power_timeout", SYSTEM) == 0


def test_period_and_early_wake(elf):
    si = Sleep(elf=elf)
    si.write(at("power", "frequency"), "I", 32768)
    si.write(at("power", "overhead"), "3I", 7, 1, 120)
    si.write(at("power", "stabilization[4]"), "3B", 1, 4, 2)
    assert si.call("sleep_timer_set", 0x40, 100) == 0
    assert si.p33.accesses == []
    assert si.call("sleep_timer_set", 0x40, 1000000) == 1
    assert bytes(si.p33.regs[i] for i in range(0x40, 0x48)) == bytes.fromhex("00007fe3 00008000")
    si.p33.counters[2] = 8192
    assert si.call("__hw_nv_timer_get_pass_time", 2) == 250000
    assert si.call("sleep_timer_remaining") == 24576


def test_client_wakeup(elf):
    si = LowPower(elf=elf)
    si.start_timers(enabled=False)
    assert si.regs[PMU_CONTROL] == 12
    assert si.read(SYSTEM, "2I") == (SYSTEM, SYSTEM)
    si.write(at("power", "suspended"), "B", 1)
    si.p33.regs.update({9: 0xD6, 0x58: 0xA0})
    si.interrupt(IRQ_CLIENTS)
    assert si.p33.regs[9] == 0xD6
    assert si.read(at("power", "suspended"), "B") == (0,)


def test_peripheral_retention(elf):
    si = Peripherals(elf=elf)
    before = {a: a | 0xFF000000 for a in peripheral_registers()}
    si.regs.update(before)
    si.call("power_io_save")
    assert si.read(at("power", "saved"), "37I") == tuple(before.values())
    adc = 0x1E3100
    assert [v for a, _, write, v in si.io if write and a == adc] == [0, 0]
    assert si.regs[0x1E1900] == before[0x1E1900] & 0xFFFF0001
    assert si.regs[0x1E1928] == before[0x1E1928] & ~(1 << 24)
    for address in range(0x1E1904, 0x1E1914, 4):
        assert si.regs[address] == 0
    assert si.regs[adc] == 0
    assert si.regs[0x1E3600] == 64
    for address in before:
        si.regs[address] = 0
    si.call("power_io_restore")
    assert [v for a, _, write, v in si.io if write and a == adc] == [
        0, 0, before[adc], before[adc] | 64]
    before[adc] |= 64
    assert {a: si.regs[a] for a in before} == before
