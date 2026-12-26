"""Read board configuration with complete, missing and erased records."""

from collections import Counter

from board import CONTROLLER
from diff_adc import Conversions
from diff_reset import load_image
from machine import RETURN, require
from records import Records

RANDOM = 0x1E3B00
BT, WINDOW, SETTINGS, TEST = 0x2A04, 0x2990, CONTROLLER+1056, CONTROLLER+614
WINDOWS = ((BT, 49), (WINDOW, 10), (SETTINGS, 32), (TEST, 6), (0x493C, 32), (0x11328, 108))


class Configuration(Records):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs[RANDOM] = 0x12345678
        self.erased = False

    def mmio(self, address, width, write, value):
        if address == RANDOM:
            self.regs[RANDOM] += 0x01010101
            self.events.append(("word", self.regs[RANDOM]))
        return super().mmio(address, width, write, value)

    def read_record(self, key, dst, size, _):
        if key not in self.records:
            self.events.append(("missing", key, size))
            return 0xffffffff
        data = self.records[key]
        if self.erased and key == 102:
            data = b"\xff"*6
        self.events.append(("read", key, size))
        require(len(data) <= size, "Record size")
        self.store(dst, data)
        return len(data)

    def load_config(self):
        if self.tracing:
            self.cpu.set_reg(7, CONTROLLER)
            self.cpu.set_reg(9, 0x1E14578)
            self.cpu.set_reg("sp", self.call_stack-320)
            self.cpu.set_reg("rets", RETURN)
            self.cpu.pc = 0x1E2C562
            self.cpu.add_breakpoint(0x1E2C744)
            self.terminated = False
            self.resume(self.cpu.pc, 30000, (0x1E2C744,))
        else:
            self.call("user_config_load", budget=30000)


def check(factory, rebuilt):
    for start, size in WINDOWS:
        require(factory.load(start, size) == rebuilt.load(start, size), f"User settings {start:#x}")
    require(factory.read(SETTINGS+6, "B") == (10,), "Fixed RF limit")
    require(factory.read(SETTINGS+24, "HHH") == (180, 340, 330), "Board thresholds")


def compare(elf, app):
    cases = ({}, {102: bytes(6)}, {102: b"\xff"*6}, {102: b"12345"},
             {102: b"normal", 101: b"name", 602: b"xy", 604: bytes(range(36)),
              601: b"\x03", 6: b"\x06", 607: bytes(range(9))},
             {102: b"normal", 101: b"A"*32}, {101: b"", 102: b"\xff"*6})
    visited = set()
    for index, data in enumerate(cases):
        a, b = Configuration(app=app), Configuration(elf=elf)
        for cpu in (a, b):
            cpu.records.update(data)
            cpu.erased = index == len(cases)-1
            cpu.load_config()
        check(a, b)
        require(a.events == b.events and a.records == b.records, "Read and write sequence")
        require(a.load(BT+31, 1) == b"\0", "Bluetooth name termination")
        if a.erased:
            require(a.load(TEST, 6) != a.load(BT+32, 6), "Independent address fallback")
        visited.update(a.coverage())
    return Counter(user_config_load=len(cases)), visited


def compare_boot(elf, app):
    a, b = Conversions(app=app), Conversions(elf=elf)
    load_image(b, elf)
    for cpu in (a, b):
        cpu.regs[RANDOM] = 0x12345678
        cpu.setup_board()
        cpu.start_adc(0, [584]*10 + [351]*10)
        cpu.responses = None
        if cpu.tracing:
            cpu.cpu.del_breakpoint(0x1E2C562)
            stop = 0x1E2C744
            cpu.cpu.add_breakpoint(stop)
            cpu.resume(cpu.cpu.pc, 300000, (stop,))
        else:
            cpu.call("user_config_load", budget=300000)
    check(a, b)
    require(a.io == b.io and a.cycles == b.cycles, "Boot address I/O")
    return Counter(boot_config=1), a.coverage()
