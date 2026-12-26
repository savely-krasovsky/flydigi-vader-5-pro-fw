"""Compare bank recovery, record indexing, compaction and returned data."""

from diff_storage import StoragePair, WINDOWS
from files import entry
from nor import BASE, GEOMETRY, VM_DATA
from storage import BUFFER
from vm import BUSY, COPIED, COPYING, CURRENT, EMPTY, VM, Vm

VM_WINDOWS = (*WINDOWS, *GEOMETRY, (VM, 368), (BUSY, 1), (VM_DATA, 0x5000), (BUFFER, 4096))


def compare(elf, app):
    pair = StoragePair(elf, app, VM_WINDOWS, Vm)
    pair.call("vm_read", 0x1E0D5C4, 5, BUFFER, 10, result=True)
    for unit in range(5):
        pair.call("flash_erase", 0x1E0D05A, unit, BASE + 0x1C300, result=True)
    # Alternate bank states include interrupted copying and interrupted erasure.
    body = entry(121, b"first") + entry(21, b"model") + entry(121, b"second")
    other = entry(121, b"alternate")
    for first in (0, EMPTY, COPYING, COPIED, CURRENT, 0x12345678):
        for second in (EMPTY, COPYING, COPIED, CURRENT):
            for machine in pair.both:
                machine.prepare(first, second, b"" if first == EMPTY else body,
                                b"" if second == EMPTY else other)
            pair.call("vm_start", 0x1E0D322, result=True, budget=500000)
            for key, size in ((0, 3), (21, 0), (21, 32), (121, 2), (121, 16), (128, 1)):
                pair.call("vm_read", 0x1E0D5C4, key, BUFFER, size, result=True)
    for size, alignment in ((1024, 1), (4096, 1), (8192, 1), (16384, 0), (32768, 1)):
        # Force collection by exceeding the threshold or leaving a bad tail.
        capacity = min(size, 16384)//2
        old = entry(1, b"x"*(capacity//3))
        large = entry(1, b"y"*(capacity//4))
        for data in (body + b"\1!\0\0", old+old+large, entry(21, b"a"*300) + b"bad!"):
            for machine in pair.both:
                machine.prepare(CURRENT, EMPTY, data, size=size, alignment=alignment)
            pair.call("vm_start", 0x1E0D322, result=True, budget=500000)
            for key in (1, 21, 121):
                pair.call("vm_read", 0x1E0D5C4, key, BUFFER, 4096, result=True, budget=100000)
    return pair.results()


def compare_writes(elf, app):
    import random
    from board import CONTROLLER

    pair = StoragePair(elf, app, (*VM_WINDOWS, (0x4FB8, 12), (0x117A8, 8),
                                  (0x6D38, 4), (CONTROLLER + 92, 1)), Vm)
    rng = random.Random(0xD69E)
    for machine in pair.both:
        machine.start_stacks()
        machine.prepare()
    pair.call("vm_write", 0x1E0D8EA, 121, BUFFER, 4, result=True)
    pair.call("vm_start", 0x1E0D322, result=True, budget=500000)
    for key, size in ((128, 1), (127, 4096), (127, 4095), (121, 0)):
        pair.call("vm_write", 0x1E0D8EA, key, BUFFER, size, result=True, budget=500000)

    for mode in (18, 19, 20):
        for machine in pair.both:
            machine.write(CONTROLLER + 92, "B", mode)
            machine.write(0x6D38, "I", 0xAABBCCDD)
        for action in (1, 1, 3):
            pair.call("records_save_mode", 0x1E0495A, action, result=True, budget=100000)

    for i in range(100):
        key = rng.choice((1, 21, 117, 121, 125, 127))
        length = rng.choice((1, 3, 4, 16, 32, 240, 256, 257, 512))
        data = rng.randbytes(length)
        for machine in pair.both:
            machine.store(BUFFER, data)
        method, address = (("vm_write", 0x1E0D8EA), ("vm_write_dma", 0x1E0D8EE),
                           ("records_write", 0x1E29B48))[i % 3]
        pair.call(method, address, key, BUFFER, length, result=True, budget=500000)
        pair.call(method, address, key, BUFFER, length//2, result=True, budget=500000)
        pair.call("vm_read", 0x1E0D5C4, key, BUFFER, 1024, result=True, budget=50000)
    return pair.results()
