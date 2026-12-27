"""Classic low-power handshake and slot timers missed while asleep."""

from diff_classic_clock import CALLBACK, CLOCK, SLOTS, STATE, WINDOWS
from diff_exchange import EXCHANGE, FLAGS, ExchangePort
from diff_le import PHASE, POWER, WAKE, radio_pair
from machine import DATA, FLASH, require

CONTROL, MASK, STATUS, CLEAR = 0x1C0000, 0x1C000C, 0x1C0010, 0x1C0018
SLEEP, FRACTION, OFFSET, COMMON = 0x1C0030, 0x1C0040, 0x1C0044, 0x1CFC40
REGISTERS = (CONTROL, MASK, STATUS, CLEAR, SLEEP, FRACTION, OFFSET, COMMON)
CLIENT = STATE+80
OPS = 0x1E217A0


class SleepPort(ExchangePort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys(REGISTERS, 0))

    def mmio(self, address, width, write, value):
        if address == SLOTS and not write and self.reads.get(SLOTS):
            self.regs[SLOTS] = self.reads[SLOTS].pop(0)
        if address not in REGISTERS:
            if SLOTS < address < SLOTS+36 and width == 2:
                require(not write, "Narrow slot timer write")
                value = self.regs[address] & 65535
                self.accesses.append((address, write, value))
                return value
            return super().mmio(address, width, write, value)
        require(width == 4, "BR/EDR sleep port width")
        if write:
            self.regs[address] = value
        else:
            if self.reads.get(address):
                self.regs[address] = self.reads[address].pop(0)
            value = self.regs[address]
        self.accesses.append((address, write, value))
        return value


def sleep_operations(pair):
    ops = pair.address(OPS, "classic_power_ops")
    # The linker merges the client name with the string pool.
    name, = pair.rebuilt.read(ops.linked, "I")
    require(FLASH <= name <= DATA-4 and
            pair.rebuilt.load(name, 4) == pair.factory.load(0x1E16456, 4) == b"edr\0",
            "EDR sleep client name")
    pair.bind_pointer(OPS, 0x1E16456, name)
    for index, (entry, symbol) in enumerate((
            (0x1E26546, "classic_sleep_timeout"),
            (0x1E26580, "classic_sleep_prepare"),
            (0x1E265A2, "classic_sleep_suspend"),
            (0x1E265C8, "classic_sleep_resume"),
            (0x1E26610, "classic_sleep_finish")), 1):
        pair.bind_pointer(OPS+4*index, entry, symbol)
    return ops


def compare(elf, app):
    pair = radio_pair(elf, app, SleepPort)
    ops = sleep_operations(pair)
    pair.windows += (*WINDOWS, (EXCHANGE, 5128), (FLAGS, 4), (ops, 36))
    client = pair.call("radio_power_register", 0x1E0EB1E, CLIENT, ops, result=True)
    require(pair.factory.read(client+8, "II") == (CLIENT, OPS), "EDR sleep operations")
    for now in (0, 1, 0x7fff, 0x7ffffff):
        for delta in (-1, 0, 1, 6, 0x41eafff, 0x41eb000):
            deadline = (now + delta) & 0x7ffffff
            for cpu in pair.both:
                cpu.regs[CLOCK] = now
                cpu.write(CLIENT+4, "I", deadline)
            timeout = pair.call("power_timeout", 0x1E0D9C0, POWER, result=True)
            expected = abs(now-deadline)*625 if deadline and 0 < delta < 0x41eb000 else 0
            require(timeout == expected & 0xffffffff, "Classic sleep timeout")

    for now in (0, 1, 0x7ffe, 0x8000, 0xffff, 0x7ffffff):
        for duration in (1, 310, 311, 312, 623, 624, 625, 936, 1249, 0xfffffffe):
            enabled = 0xff if duration & 1 else duration & 0xff
            for cpu in pair.both:
                cpu.regs.update({CLOCK: now, CONTROL: 0x107, MASK: 2, COMMON: 0x80,
                                 SLEEP: 8, WAKE: 0x80, PHASE: 0})
                cpu.reads[COMMON] = [0x80, 0x480, 0x1480]
                cpu.reads[PHASE] = [0x800, 0x800, 0]
                cpu.regs[SLOTS] = 0xff0000 | enabled
                cpu.write(STATE+96, "B", 0xff)
                for i, delta in enumerate((0, -1, -32766, -32767, -32768, 1, 32767, 32768)):
                    cpu.regs[SLOTS+4+i*4] = (now+delta) & 0xffffffff
                    cpu.write(STATE+16+i*8, "II", i, CALLBACK | (i & 1))
            pair.call("power_suspend", 0x1E0DBE8, POWER, duration)
            require(pair.factory.regs[MASK] == 4, "Slot interrupt during sleep")
            for cpu in pair.both:
                cpu.reads[STATUS] = [0, 0, 4]
                cpu.reads[SLEEP] = [0x80000004, 0x8000000c, 0x80000004]
            pair.call("power_resume_clients", 0x1E0D8F2, duration)
            regs = pair.factory.regs
            expected = duration - (duration % 625 in (311, 624))
            require(regs[FRACTION] == expected % 625, "BR/EDR phase boundary")
            require(regs[OFFSET] == 0x80000000 | (expected // 625 << 1), "Half slots")
            require(regs[MASK] == 6 and regs[WAKE] == 0x82, "Wake handshake")
            require(not any(pair.factory.reads.values()), "Incomplete handshake")
            require(pair.factory.events == pair.rebuilt.events, "Resumed callbacks")
            fired = [1, 2] if now & 0x8000 else [1, 2, 3, 4, 7]
            fired = [i for i in fired if enabled & (1 << i)]
            require(pair.factory.events == fired, f"Overdue slots at {now:#x}")
            require(pair.factory.read(STATE+96, "B") == (0xff ^ sum(1 << i for i in fired if i & 1),),
                    "One-shot slots")
    recheck_missed_slots(pair)
    return pair.results()


def recheck_missed_slots(pair):
    # Slot 0 starts disabled. Slot 1 expires, then loses its enable bit
    # before dispatch. Slot 2 becomes enabled on the next recheck. The
    # controller carries slot 1's expiry over to this new timer without
    # reading its still-future deadline. An active slot resets the test.
    for cpu in pair.both:
        cpu.events.clear()
        cpu.regs.update({STATUS: 4, SLEEP: 0, CLOCK: 10})
        cpu.reads[SLEEP] = [0, 0]
        cpu.reads[SLOTS] = [0x32, 0x32, 0x30, 0x30, 0x34]
        cpu.write(STATE+96, "B", 0xff)
        for i in range(8):
            cpu.regs[SLOTS+4+i*4] = 9 if i in (1, 5) else 11
            cpu.write(STATE+16+i*8, "II", i, CALLBACK | 1)
    pair.call("classic_sleep_finish", 0x1E26610, CLIENT, 625)
    for cpu in pair.both:
        require(cpu.events == [2, 5], "Slot enable recheck after wake")
        require(cpu.regs[SLOTS] == 1 << 4, "Only the future timer remains enabled")
        require(cpu.read(STATE+96, "B") == (0xdb,), "Retain the canceled timer owner")
