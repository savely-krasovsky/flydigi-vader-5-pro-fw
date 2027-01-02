"""Command Complete and controller side effects across the Classic settings table."""

from addresses import at
from machine import require
from test_diff_discovery import DATA, command, deliver, event, setup


def complete(pair, opcode, extra=b"", status=0):
    expected = bytes([14, 4+len(extra), 1]) + opcode.to_bytes(2, "little") + bytes([status]) + extra
    reply = event(pair)
    require(reply == expected, f"Command {opcode:#06x}: {reply!r} != {expected!r}")


def test_baseband_commands(elf, app):
    pair = setup(elf, app)
    pair.windows += ((DATA, 512),)
    handled = {
        0x0c05, 0x0c09, 0x0c0a, 0x0c0d, 0x0c11, 0x0c12, 0x0c13, 0x0c14,
        0x0c15, 0x0c16, 0x0c18, 0x0c1a, 0x0c1b, 0x0c1c, 0x0c1d, 0x0c1e,
        0x0c1f, 0x0c20, 0x0c23, 0x0c24, 0x0c25, 0x0c26, 0x0c27, 0x0c28,
        0x0c2d, 0x0c2e, 0x0c2f, 0x0c31, 0x0c33, 0x0c36, 0x0c37, 0x0c38,
        0x0c39, 0x0c3a, 0x0c3f, 0x0c43, 0x0c45, 0x0c46, 0x0c47, 0x0c52,
        0x0c55, 0x0c56, 0x0c58, 0x0c6d,
    }
    silent = {0x0c2e, 0x0c2f, 0x0c31}
    for i in range(0x70):
        opcode = 0x0c00 + i
        data = b"\x35\x02\xab\xd4\x35\x61\x73\0"
        if opcode == 0x0c52:
            data = b"\x00\x03\x09SI\x00"
        for cpu in pair.both:
            cpu.store(DATA, data.ljust(256, b"\0"))
        result = pair.call("classic_baseband_command", opcode, DATA,
                           result=True, budget=60000)
        require(result == int(opcode in handled), f"Baseband command {opcode:#06x}")
        reply = event(pair)
        require(bool(reply) == bool(result and opcode not in silent), f"Event {opcode:#06x}")
        if reply:
            require(reply[0] == 14 and reply[1] == len(reply)-2 and
                    int.from_bytes(reply[3:5], "little") == opcode, "Command completion header")
    return pair.results()


def test_settings(elf, app):
    pair = setup(elf, app)
    for name in (b"", b"Vader 5 Pro", b"x"*31, b"SI"):
        command(pair, 0x0c13, name.ljust(248, b"\0"))
        complete(pair, 0x0c13)
        command(pair, 0x0c14)
        complete(pair, 0x0c14, name.ljust(248, b"\0"))
    for write, read, data in ((0x0a, 9, b"\1"), (0x1c, 0x1b, b"\x00\x08\x12\x00"),
                              (0x1e, 0x1d, b"\x00\x10\x18\x00"), (0x20, 0x1f, b"\1"),
                              (0x24, 0x23, b"\x08\x25\x81"), (0x24, 0x23, b"\x08\x25\x01"),
                              (0x56, 0x55, b"\1"), (0x56, 0x55, b"\0")):
        command(pair, 0x0c00 + write, data)
        complete(pair, 0x0c00 + write)
        if write == 0x24:
            require(pair.factory.read(at("classic_device", "device_class"), "I") ==
                    (int.from_bytes(data, "little"),),
                    "Write all 24 device class bits without sign extension")
        command(pair, 0x0c00 + read)
        complete(pair, 0x0c00 + read, data)
    command(pair, 0x0c33, bytes.fromhex("4000 10 0800 0400"))
    complete(pair, 0x0c33)
    require(pair.factory.read(at("hci_info", "host"), "4H") == (64, 16, 8, 4),
            "Host buffer capacity")
    command(pair, 0x0c33, bytes.fromhex("3412 56 789a bcde"))
    complete(pair, 0x0c33)
    require(pair.factory.read(at("hci_info", "host"), "4H") == (0x1234, 0x56, 0x9a78, 0xdebc),
            "Host buffer count and length widths")
    handle = bytes.fromhex("e10a")
    command(pair, 0x0c27, handle)
    complete(pair, 0x0c27, handle)
    command(pair, 0x0c36, handle)
    complete(pair, 0x0c36, handle+b"\0\0")
    for length in (0, 2, 16, 17, 128, 0, 12):
        fields = bytes([length-1])+bytes(range(length-1)) if length else b""
        command(pair, 0x0c52, b"\0" + fields.ljust(240, b"\0"))
        complete(pair, 0x0c52)
        size, kind, payload = pair.factory.read(at("classic_device", "response.length"), "BBI")
        require(size == length and kind == (3 if length < 17 else 10), "Inquiry response size")
        require(payload and pair.factory.load(payload, length) == fields, "Inquiry response data")
    fields = bytes.fromhex("020106 03095349 0909") + b"Vader 5P"
    command(pair, 0x0c52, b"\0" + fields.ljust(240, b"\0"))
    complete(pair, 0x0c52)
    size, kind, payload = pair.factory.read(at("classic_device", "response.length"), "BBI")
    require((size, kind) == (len(fields), 10) and pair.factory.load(payload, size) == fields,
            "Inquiry response spans all nonempty fields")
    command(pair, 0x0c1a, b"\3")
    complete(pair, 0x0c1a)
    deliver(pair, 1000)
    command(pair, 0x0c02)
    complete(pair, 0x0c02, status=1)
    return pair.results()


def test_bounds(elf, app):
    class ControllerAssertion(Exception):
        pass

    def stop(*_):
        raise ControllerAssertion

    pair = setup(elf, app)
    for opcode, data in ((0x0c13, b"x"*32 + b"\0"), (0x0c52, b"\0\x80" + b"x"*128 + b"\0")):
        for cpu in pair.both:
            cpu.store(DATA, data)
            cpu.hook(cpu.symbols["cpu_assert_debug"], stop)
            try:
                cpu.call(cpu.symbols["classic_baseband_command"], opcode, DATA)
            except ControllerAssertion:
                continue
            raise AssertionError(f"Missing controller assertion for {opcode:#06x}")
        pair.check("Classic parameter capacity")
    return pair.results()
