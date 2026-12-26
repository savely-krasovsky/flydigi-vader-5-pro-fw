"""Verify SI low-power votes and the installed tick callbacks."""

import unittest

from context import TIMER
from kernel import DEADLINE, SCHEDULER, seed_scheduler
from machine import ELF
from sleep import IRQ_CLIENTS, PMU_CONTROL, POWER, SYSTEM, TIMERS, USB_IDLE, LowPower, Sleep


class SleepTests(unittest.TestCase):
    def test_tick_callbacks(self):
        si = Sleep(elf=ELF)
        ops = si.register()
        self.assertEqual(si.read(ops, "9I"), (0, si.symbols["sleep_timeout"], 0,
                         si.symbols["tick_pause"], si.symbols["tick_resume"], 0, 0, 0, 0))
        seed_scheduler(si, (0,))
        si.write(SCHEDULER, "I", 2)
        si.write(DEADLINE, "I", 3)
        self.assertEqual(si.call("power_timeout", SYSTEM), 0)
        si.write(USB_IDLE, "I", 1)
        self.assertEqual(si.call("power_timeout", SYSTEM), 30000)
        si.call("power_suspend", SYSTEM, 30000)
        self.assertEqual(si.regs[TIMER], 64)
        si.call("power_resume", 29500)
        self.assertEqual(si.regs[TIMER], 65)
        self.assertEqual(si.call("power_timeout", SYSTEM), 10000)
        si.write(TIMERS, "I", 0x7000)
        self.assertEqual(si.call("power_timeout", SYSTEM), 0)

    def test_period_and_early_wake(self):
        si = Sleep(elf=ELF)
        si.write(POWER + 328, "I", 32768)
        si.write(POWER + 28, "3I", 7, 1, 120)
        si.write(POWER + 348, "3B", 1, 4, 2)
        self.assertEqual(si.call("sleep_timer_set", 0x40, 100), 0)
        self.assertEqual(si.p33.accesses, [])
        self.assertEqual(si.call("sleep_timer_set", 0x40, 1000000), 1)
        self.assertEqual(bytes(si.p33.regs[i] for i in range(0x40, 0x48)),
                         bytes.fromhex("00007fe3 00008000"))
        si.p33.counters[2] = 8192
        self.assertEqual(si.call("sleep_timer_elapsed", 2), 250000)
        self.assertEqual(si.call("sleep_timer_remaining"), 24576)

    def test_client_wakeup(self):
        si = LowPower(elf=ELF)
        si.start_timers(enabled=False)
        self.assertEqual(si.regs[PMU_CONTROL], 12)
        self.assertEqual(si.read(SYSTEM, "2I"), (SYSTEM, SYSTEM))
        si.write(POWER + 44, "B", 1)
        si.p33.regs.update({9: 0xD6, 0x58: 0xA0})
        si.interrupt(IRQ_CLIENTS)
        self.assertEqual(si.p33.regs[9], 0xD6)
        self.assertEqual(si.read(POWER + 44, "B"), (0,))

    def test_peripheral_retention(self):
        from sleep import Peripherals, peripheral_registers

        si = Peripherals(elf=ELF)
        before = {a: a | 0xFF000000 for a in peripheral_registers()}
        si.regs.update(before)
        si.call("power_io_save")
        self.assertEqual(si.read(POWER + 68, "37I"), tuple(before.values()))
        adc = 0x1E3100
        self.assertEqual([v for a, _, write, v in si.io if write and a == adc], [0, 0])
        self.assertEqual(si.regs[0x1E1900], before[0x1E1900] & 0xFFFF0001)
        self.assertEqual(si.regs[0x1E1928], before[0x1E1928] & ~(1 << 24))
        for address in range(0x1E1904, 0x1E1914, 4):
            self.assertEqual(si.regs[address], 0)
        self.assertEqual(si.regs[adc], 0)
        self.assertEqual(si.regs[0x1E3600], 64)
        for address in before:
            si.regs[address] = 0
        si.call("power_io_restore")
        self.assertEqual([v for a, _, write, v in si.io if write and a == adc],
                         [0, 0, before[adc], before[adc] | 64])
        before[adc] |= 64
        self.assertEqual({a: si.regs[a] for a in before}, before)
