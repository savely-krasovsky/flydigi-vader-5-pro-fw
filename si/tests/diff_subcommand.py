"""Exercise Switch report 01 over both USB and the Classic ACL channel."""

from itertools import product
from random import Random
from struct import pack_into

from board import Board, CONTROLLER, INPUT
from diff_kernel import KernelPair
from machine import require


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 6712), (0x72D8, 2), (INPUT, 80)), Board)
    rng = Random(0x1E05E4E)

    def submit(usb, command, args, *, matching=False, extended=False, pending=False):
        state = bytearray(rng.randbytes(6712))
        state[121], state[123], state[312] = 0x31 if extended else 0x30, command, 0
        state[440], state[516], state[520], state[524] = pending, rng.randrange(2), usb, 0
        pack_into("<I", state, 336, rng.choice((0, 1, 4)))
        if matching:
            state[626:632] = args[1:7][::-1]
        frame = bytearray(rng.randbytes(80))
        view = memoryview(frame)[0 if usb else 9:]
        view[0], view[10] = 1, command
        view[11:11+len(args)] = args
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.store(INPUT, frame)
        try:
            pair.call("switch_subcommand", 0x1E05E4E, INPUT, budget=12000)
            a, b = pair.both
            require(a.events == b.events, f"HCI packets {a.events} != {b.events}")
        except AssertionError as error:
            raise AssertionError(f"USB {usb}, command {command:#x}, data {args.hex()}: {error}") from error
        packets = [packet[9:] for kind, channel, packet in a.events if kind == "hci" and channel == 2]
        if command == 0x43:
            require(not packets and a.read(CONTROLLER+524, "B") == (0,), "Ignored IMU read")
            return
        if usb:
            require(not packets and a.read(CONTROLLER+524, "B") == (1,), "Pending USB reply")
            reply = a.load(CONTROLLER+1692, 49)
        else:
            require(len(packets) == 1, "One ACL reply")
            reply, = packets
        require(len(reply) == 49 and reply[0] == 0x21 and reply[14] == command, "Subcommand echo")
        if command == 0x40:
            require(a.read(CONTROLLER+129, "B") == (1,), "IMU forced on")
        return reply

    for usb, command in product((0, 1), range(256)):
        submit(usb, command, bytes((0x10, 0x60, 0, 0, 12)))
    for usb, code, arg, pending, extended in product(
            (0, 1), (3, 6, 0x21, 0x22, 0x30, 0x40, 0x48),
            (0, 1, 2, 0x21, 0x30, 0x31, 0x3f, 0xff), (0, 1), (0, 1)):
        submit(usb, code, bytes((arg, 0, 4)), pending=pending, extended=extended)
    for usb, step, matching in product((0, 1), range(6), (0, 1)):
        reply = submit(usb, 1, bytes((step,)) + rng.randbytes(6), matching=matching)
        if usb and (step == 1 or (step == 4 and not matching)):
            require(reply[25:39] == b"Pro Controller", "Wired pairing name")
    for usb, command, (addr, size) in product((0, 1), (16, 17),
            ((0, 1), (0x5fff, 1), (0x6000, 24), (0x6020, 24), (0x603d, 18),
             (0x6050, 13), (0x60a8, 24), (0x60a9, 1), (0x60bf, 1), (0x60c0, 1),
             (0x8000, 29), (0x8010, 22), (0x8028, 24), (0x803f, 1), (0x8040, 1))):
        header = addr.to_bytes(4, "little") + bytes((size,))
        reply = submit(usb, command, header + rng.randbytes(size))
        if command == 16 and reply[13] == 0x90:
            require(reply[15:20] == header, "SPI address and length")
    return pair.results()
