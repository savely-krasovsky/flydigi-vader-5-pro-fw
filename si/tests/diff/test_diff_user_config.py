"""Read board configuration with complete, missing and erased records."""

from collections import Counter

from addresses import at, size
from app_stages import (ADC_SETUP, BOARD_POWER, CONFIGURATION, DEVICES, FRAME, PORTS, SLEEP_SOURCE,
                        call_stage, check_frame, stage)
from board import CONTROLLER, controller
from machine import RETURN, require
from pointers import PointerBindings
from power_cycle import BOARD_CALLBACKS
from records import Records
from sleep import POWER
from test_diff_adc import Conversions
from test_diff_board_start import compare_io
from test_diff_reset import load_image

RANDOM = 0x1E3B00
BT, WINDOW = at("bluetooth_settings"), at("sniff_window")
SETTINGS, TEST = controller("settings"), controller("test_address")
WINDOWS = ((BT, size("BluetoothSettings")), (WINDOW, size("SniffWindow")), (SETTINGS, 32),
           (TEST, 6), (at("radio_config"), 32), (at("baseband"), size("Baseband")),
           (at("classic_rx_resumed"), size("classic_rx_resumed")))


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

    def read_record(self, key, dst, capacity, _):
        if self.factory:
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
            self.events.append(("missing", key, capacity))
            return 0xffffffff
        data = self.records[key]
        if self.erased and key == 102:
            data = b"\xff"*6
        self.events.append(("read", key, capacity))
        require(len(data) <= capacity, "Record size")
        self.store(dst, data)
        return len(data)

    def load_config(self, fill=0):
        # A short record leaves the rest of its local buffer as it was.
        self.store(self.call_stack-FRAME, bytes([fill]) * FRAME)
        if not self.factory:
            call_stage(self, CONFIGURATION, DEVICES)
            return
        # At the end of ADC startup the controller and the literal pool
        # are still live in the task frame on both CPUs.
        self.cpu.set_reg(7, CONTROLLER)
        self.cpu.set_reg(9, self.symbols["literals"])
        self.cpu.set_reg("sp", self.call_stack-FRAME)
        self.cpu.pc = stage(self, CONFIGURATION)
        stop = stage(self, DEVICES)
        self.cpu.set_reg("rets", RETURN)
        self.cpu.add_breakpoint(stop)
        self.terminated = False
        require(self.resume(self.cpu.pc, 30000, (stop,)) == stop, "Configuration complete")


class PowerRead(Configuration):
    """Interrupt the first publication to distinguish fallback from override."""

    watching = False

    def read_record(self, key, dst, capacity, unused):
        result = super().read_record(key, dst, capacity, unused)
        if key == 601:
            require(dst == self.at(controller("settings.rf_power")) and capacity == 1,
                    "RF record destination")
            self.watching = True
        return result

    def run(self, count):
        if not self.watching:
            return super().run(count)
        steps = super().run(1)
        if self.read(controller("settings.rf_power"), "B") == (10,):
            self.write(controller("settings.rf_power"), "B", 42)
            self.watching = False
        return steps


class WindowRead(Configuration):
    """Record each observable change to the shared sniff parameters."""

    changes = None

    def read_record(self, key, dst, capacity, unused):
        result = super().read_record(key, dst, capacity, unused)
        if key == 607:
            self.changes = [self.load(WINDOW, size("SniffWindow"))]
        return result

    def run(self, count):
        if self.changes is None:
            return super().run(count)
        steps = super().run(1)
        state = self.load(WINDOW, size("SniffWindow"))
        if self.changes[-1] != state:
            self.changes.append(state)
        return steps


def check(factory, rebuilt):
    pointers = PointerBindings()
    pointers.bind(at("baseband", "window"), factory.at(WINDOW), rebuilt.at(WINDOW))
    for start, length in WINDOWS:
        require(pointers.expected(start, factory.load(start, length)) == rebuilt.load(start, length),
                f"User settings {start:#x}")
    require(factory.read(controller("settings.rf_power"), "B") == (10,), "Fixed RF limit")
    require(factory.read(controller("settings.auto_off_seconds"), "HHH") == (180, 340, 330),
            "Board thresholds")


def test_user_config(elf, app):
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
        require(a.load(at("bluetooth_settings", "name[31]"), 1) == b"\0",
                "Bluetooth name termination")
        if a.erased:
            require(a.load(TEST, 6) != a.load(at("bluetooth_settings", "address"), 6),
                    "Independent address fallback")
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
            require(a.read(controller("settings.dac_gain"), "BB") == (fill, 0x35),
                    "Short AEC gain pair")
            if lrc:
                require(a.load(WINDOW, 9) == lrc.ljust(9, bytes([fill])), "Short LRC record")
            visited.update(a.coverage())
            partial += 1
    power_cases = (({}, 10), ({601: b""}, 42), ({601: b"\x03"}, 42))
    for records, expected in power_cases:
        for cpu in (PowerRead(app=app), PowerRead(elf=elf)):
            cpu.records.update(records)
            cpu.write(controller("settings.rf_power"), "B", 3)
            cpu.load_config()
            require(not cpu.watching and
                    cpu.read(controller("settings.rf_power"), "B") == (expected,),
                    "RF record fallback and board override")
            if cpu.factory:
                visited.update(cpu.coverage())
    record = bytes(range(1, 10))
    for cpu in (WindowRead(app=app), WindowRead(elf=elf)):
        cpu.store(WINDOW, b"\xa5"*10)
        cpu.records[607] = record
        cpu.load_config()
        require(cpu.changes == [record[:length].ljust(10, b"\xa5")
                                for length in (0, 2, 4, 6, 8, 9)],
                "LRC parameters before policy, preserving the tail byte")
        if cpu.factory:
            visited.update(cpu.coverage())
    return Counter(user_config_load=len(cases), partial_settings=partial, sniff_settings=1,
                   rf_power_override=len(power_cases)), visited


def startup_trace(cpu):
    """Observe the live task, including the stages inlined in the factory image."""
    events = []

    def read(key, _, capacity, unused):
        if key == 123:
            for offset, name in BOARD_CALLBACKS:
                require(cpu.read(POWER + offset, "I") == (cpu.symbols[name],),
                        f"{name} before board settings")
        events.append((key, capacity))

    cpu.observe_call("records_read", read)
    for name in ("sd_start", "records_start", "wake_configure"):
        cpu.observe_call(name, lambda *_, name=name: events.append(name))
    for boundary in (PORTS, SLEEP_SOURCE, BOARD_POWER, ADC_SETUP, CONFIGURATION):
        cpu.observe_call(stage(cpu, boundary), lambda *_, name=boundary.function: events.append(name))
    return events


def test_boot(elf, app):
    a, b = Conversions(app=app), Conversions(elf=elf)
    load_image(b, elf)
    factory, rebuilt = startup_trace(a), startup_trace(b)
    for cpu in (a, b):
        cpu.regs[RANDOM] = 0x12345678
        cpu.samples = iter([584]*10 + [351]*10)
        cpu.boot()
        cpu.write(at("boot_info", "trim"), "H", 0)
        top = cpu.cpu.get_reg("sp")
        stop = stage(cpu, DEVICES)
        cpu.cpu.add_breakpoint(stop)
        require(cpu.resume(cpu.cpu.pc, 1800000, (stop,)) == stop, "Boot configuration")
        check_frame(cpu, top, "Application task stack")
        require(next(cpu.samples, None) is None, "Unused trim samples")
    require(factory == rebuilt, f"Startup before devices: {factory} != {rebuilt}")
    check(a, b)
    compare_io(a, b, "Boot address I/O")
    return Counter(boot_config=1), a.coverage()
