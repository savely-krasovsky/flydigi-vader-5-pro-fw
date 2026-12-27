"""Read board configuration with complete, missing and erased records."""

from collections import Counter

from board import CONTROLLER
from diff_adc import Conversions
from diff_boot import BOOT
from diff_reset import load_image
from machine import RETURN, require
from records import Records

RANDOM = 0x1E3B00
BT, WINDOW, SETTINGS, TEST = 0x2A04, 0x2990, CONTROLLER+1056, CONTROLLER+614
FRAME = 320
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
        # Check the actual call frame, including locals the callee never writes.
        frame = self.call_stack - FRAME
        require(self.cpu.get_reg("sp") == frame, "Application settings frame")
        buffers = {101: 192, 604: 156, 6: 155, 607: 128}
        if key == 102 and dst != TEST:
            require(dst == frame + 149, "Local address buffer")
        if key in buffers:
            require(dst == frame + buffers[key], f"Buffer for record {key}")
        if key == 101:
            require(self.load(dst, 128) == bytes(128), "Name parser workspace")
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

    def load_config(self, fill=0):
        self.store(self.call_stack-FRAME, bytes([fill]) * FRAME)
        if self.tracing:
            self.cpu.set_reg(7, CONTROLLER)
            self.cpu.set_reg(9, 0x1E14578)
            self.cpu.set_reg("sp", self.call_stack-FRAME)
            self.cpu.pc = 0x1E2C562
            stop = 0x1E2C744
        else:
            # Configuration is inlined in app_core. Isolate it by skipping the
            # two earlier initialization calls only in this record fixture.
            for name in ("board_init", "adc_start"):
                self.hook(self.symbols[name], lambda *_: None)
            self.cpu.set_reg("sp", self.call_stack)
            self.cpu.pc = self.symbols["app_core"]
            stop = self.symbols["devices_start"]
        self.cpu.set_reg("rets", RETURN)
        self.cpu.add_breakpoint(stop)
        self.terminated = False
        require(self.resume(self.cpu.pc, 30000, (stop,)) == stop, "Configuration complete")


class PowerRead(Configuration):
    """Interrupt the first publication to distinguish fallback from override."""

    watching = False

    def read_record(self, key, dst, size, unused):
        result = super().read_record(key, dst, size, unused)
        if key == 601:
            require(dst == SETTINGS+6 and size == 1, "RF record destination")
            self.watching = True
        return result

    def run(self, count):
        if not self.watching:
            return super().run(count)
        steps = super().run(1)
        if self.read(SETTINGS+6, "B") == (10,):
            self.write(SETTINGS+6, "B", 42)
            self.watching = False
        return steps


class WindowRead(Configuration):
    """Record each observable change to the shared sniff parameters."""

    changes = None

    def read_record(self, key, dst, size, unused):
        result = super().read_record(key, dst, size, unused)
        if key == 607:
            self.changes = [self.load(WINDOW, 10)]
        return result

    def run(self, count):
        if self.changes is None:
            return super().run(count)
        steps = super().run(1)
        state = self.load(WINDOW, 10)
        if self.changes[-1] != state:
            self.changes.append(state)
        return steps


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
    partial = 0
    for fill in (0x00, 0x5A, 0xFF):
        for length in range(10):
            a, b = Configuration(app=app), Configuration(elf=elf)
            lrc = bytes(range(1, length+1))
            for cpu in (a, b):
                cpu.records.update({604: b"\x35", 607: lrc, 102: b"normal"})
                cpu.load_config(fill)
            check(a, b)
            require(a.events == b.events, "Partial configuration sequence")
            require(a.read(SETTINGS+4, "BB") == (fill, 0x35), "Short AEC gain pair")
            if lrc:
                require(a.load(WINDOW, 9) == lrc.ljust(9, bytes([fill])), "Short LRC record")
            visited.update(a.coverage())
            partial += 1
    power_cases = (({}, 10), ({601: b""}, 42), ({601: b"\x03"}, 42))
    for records, expected in power_cases:
        for cpu in (PowerRead(app=app), PowerRead(elf=elf)):
            cpu.records.update(records)
            cpu.write(SETTINGS+6, "B", 3)
            cpu.load_config()
            require(not cpu.watching and cpu.read(SETTINGS+6, "B") == (expected,),
                    "RF record fallback and board override")
            if cpu.tracing:
                visited.update(cpu.coverage())
    record = bytes(range(1, 10))
    for cpu in (WindowRead(app=app), WindowRead(elf=elf)):
        cpu.store(WINDOW, b"\xa5"*10)
        cpu.records[607] = record
        cpu.load_config()
        require(cpu.changes == [record[:size].ljust(10, b"\xa5") for size in (0, 2, 4, 6, 8, 9)],
                "LRC parameters before policy, preserving the tail byte")
        if cpu.tracing:
            visited.update(cpu.coverage())
    return Counter(user_config_load=len(cases), partial_settings=partial, sniff_settings=1,
                   rf_power_override=len(power_cases)), visited


class SettingsBoot(Conversions):
    def exchange(self, byte):
        if self.selected_bytes == [(1, False, 5)]:
            self.responses = None
        return super().exchange(byte)


def compare_boot(elf, app):
    a, b = SettingsBoot(app=app), SettingsBoot(elf=elf)
    load_image(b, elf)
    for cpu in (a, b):
        cpu.regs[RANDOM] = 0x12345678
        cpu.samples = iter([584]*10 + [351]*10)
        cpu.boot()
        cpu.write(BOOT+30, "H", 0)
        top = cpu.cpu.get_reg("sp")
        stop = cpu.symbols.get("devices_start", 0x1E2C744)
        cpu.cpu.add_breakpoint(stop)
        require(cpu.resume(cpu.cpu.pc, 1800000, (stop,)) == stop, "Boot configuration")
        require(cpu.cpu.get_reg("sp") == top-FRAME, "Application task stack")
        require(next(cpu.samples, None) is None, "Unused trim samples")
    check(a, b)
    require(a.io == b.io and a.cycles == b.cycles, "Boot address I/O")
    return Counter(boot_config=1), a.coverage()
