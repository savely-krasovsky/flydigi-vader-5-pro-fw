"""Check L2CAP channel allocation and H4 report framing against 3.6.0.5."""

from itertools import product
from random import Random
from struct import pack

from board import Board, CONTROLLER
from diff_memory import MemoryPair
from machine import require

BUFFER = 0x18200
STATE = CONTROLLER+176


def compare(elf, app):
    rng = Random(0x1E0FB10)
    pair = MemoryPair(elf, app, ((CONTROLLER, 520), (BUFFER-8, 80), (0x28000, 0x3f00)), Board)
    state = rng.randbytes(520)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.store(CONTROLLER, state)
    pair.call("channels_reset", 0x1E0310A)
    require(pair.factory.read(STATE, "7H") == (63, 0, 0, 0, 0, 0, 0), "No open channels")
    require(pair.factory.read(CONTROLLER+88, "4B") == (48, 0, 0, 0), "Default ACL handle")
    for last, service, identifier in product((0, 63, 254, 255, 256, 65535), (0, 1, 17, 19, 255), (0, 255)):
        for cpu in pair.both:
            cpu.write(STATE, "H", last)
            cpu.write(CONTROLLER+89, "B", identifier)
        pair.call("channels_connect", 0x1E0FB10, service)
        cid = (last+1) & 0xffff
        if cid > 255:
            cid = 68
        psm = service if service in (1, 19) else 17
        request = pack("<HHHHBBHHH", 0x2030, 12, 8, 1, 2, (identifier+1) & 255, 4, psm, cid)
        require(pair.factory.events == pair.rebuilt.events == [("hci", 2, request)], "Connect request")
    for size in (0, 1, 2, 8, 64, 250, 251, 255, 256, 1024, 65535):
        for cpu in pair.both:
            cpu.write(STATE+8, "H", 0xabcd)
        pair.call("hid_input_header", 0x1E0518E, size, BUFFER)
        require(pair.factory.read(BUFFER, "BHHHHB") ==
                (2, 0x2030, (size+5) & 65535, (size+1) & 65535, 0xabcd, 0xa1), "ACL and L2CAP lengths")
    for status in (0, 1, 2, 4, 0x80, 0xff):
        pair.call("hid_send_status", 0x1E051C4, status)
        packet = pack("<HHHHBBB", 0x2030, 7, 3, 0xabcd, 0xa1, 2, status)
        require(pair.factory.events == pair.rebuilt.events == [("hci", 2, packet)], "HID status")
    require(pair.factory.read(CONTROLLER+452, "I") == (66,), "Host ACL accounting")
    return pair.results()
