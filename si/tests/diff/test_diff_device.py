"""BR23 driver dispatch, block parameter order and final reference release."""

import itertools

from addresses import at, field
from machine import require
from memory import Memory
from test_diff_memory import MemoryPair

HANDLE, OPS, BUFFER = 0x1D000, 0x1D020, 0x1D100
READ, WRITE, CONTROL, CLOSE = 0x1DF0600, 0x1DF0602, 0x1DF0604, 0x1DF0606
OPEN, REGISTRY = 0x1DF0608, at("devices")


def check_open(pair):
    # This board only registers a charger with an init method. For open and
    # close, substitute a RAM operations table in each model's node data.
    for cpu in pair.both:
        cpu.write(REGISTRY + field("DeviceNode.ops"), "I", OPS)
        cpu.write(OPS, "8I", 0, 0, OPEN, READ, WRITE, 0, CONTROL, CLOSE)
        cpu.write(HANDLE, "3I", 0, 0, 0)
        cpu.write(BUFFER, "16s", b"ch?rge")

        def open_driver(name, result, argument, _, model=cpu):
            model.events.append((OPEN, name, argument))
            if not argument:
                return -1
            model.write(result, "I", HANDLE)
            return 0

        cpu.hook(OPEN, open_driver)

    for argument, count in ((0, 0), (BUFFER + 16, 1), (BUFFER + 32, 2)):
        handle = pair.call("device_open", BUFFER, argument, result=True)
        require(handle == (HANDLE if count else 0), "Driver open result")
        for cpu in pair.both:
            require(cpu.events == [(OPEN, BUFFER, argument)], "Open callback parameters")
            require(cpu.read(HANDLE, "3I") == (count, 0, OPS if count else 0),
                    "Driver reference and operations")
    for count in (1, 0):
        pair.call("device_close", HANDLE, result=True)
        for cpu in pair.both:
            require(cpu.read(HANDLE, "I") == (count,), "Driver reference release")
            require(cpu.events == ([] if count else [(CLOSE, (HANDLE,))]),
                    "Driver close on final reference")


class DeviceMemory(Memory):
    # Include both name buffers so a read past the terminator is visible.
    ordered_windows = ((HANDLE, 128), (BUFFER, 64))


def test_device(elf, app):
    pair = MemoryPair(elf, app, DeviceMemory.ordered_windows, DeviceMemory)
    for device in pair.both:
        for address, count in ((READ, 4), (WRITE, 4), (CONTROL, 3), (CLOSE, 1)):
            def operation(*args, pc=address, size=count, model=device):
                model.events.append((pc, args[:size]))
                return pc & 0xFFF
            device.hook(address, operation)
    names = (b"", b"sd0", b"sd1", b"s*0", b"s?1", b"*", b"sd0:", b"?d?", b"charge", b"ch*rge",
             b"sd0\0ignored", b"sd\xff")
    for a, b in itertools.product(names, repeat=2):
        for device in pair.both:
            device.write(BUFFER, "16s16s", a, b)
        pair.call("device_name_compare", BUFFER, BUFFER + 16, result=True)
    for name in (b"sd0", b"udisk0", b"spi", b""):
        for device in pair.both:
            device.write(BUFFER, "16s", name)
        result = pair.call("device_open", BUFFER, 0, result=True)
        require(result == 0, "Unexpected block device")
    for installed in (False, True):
        for device in pair.both:
            device.write(HANDLE, "3I", 2, 0, OPS)
            if installed:
                device.write(OPS, "8I", 0, 0, 0, READ, WRITE, 0, CONTROL, CLOSE)
        for name, args, expected in (
                ("device_read", (BUFFER, 8, 13), [(READ, (HANDLE, BUFFER, 13, 8))]),
                ("device_write", (BUFFER, 33, 7), [(WRITE, (HANDLE, BUFFER, 7, 33))]),
                ("device_control", (11, 22), [(CONTROL, (HANDLE, 11, 22))]),
                ("device_close", (), []),
                ("device_close", (), [(CLOSE, (HANDLE,))])):
            pair.call(name, HANDLE, *args, result=True)
            require(pair.factory.events == pair.rebuilt.events == (expected if installed else []),
                    f"{name}: driver callback")
    check_open(pair)
    return pair.results()
