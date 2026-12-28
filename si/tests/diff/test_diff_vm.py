"""Compare bank recovery, record indexing, compaction and returned data."""

import random

from addresses import at, size
from board import CONTROLLER, MODE, controller, packet
from bus import Bus
from files import entry
from flash_port import SpiFlash
from machine import require
from nor import BASE, GEOMETRY, PARTITION, VM_DATA
from p33 import WRITE
from storage import BUFFER
from test_diff_storage import StoragePair, WINDOWS
from vm import BUSY, COPIED, COPYING, CURRENT, EMPTY, VM, Vm

VM_WINDOWS = (*WINDOWS, *GEOMETRY, (VM, size("VmState")), (BUSY, 1), (VM_DATA, 0x5000),
              (BUFFER, 4096))


def test_vm(elf, app):
    pair = StoragePair(elf, app, VM_WINDOWS, Vm)
    pair.call("vm_read", 5, BUFFER, 10, result=True)
    for unit in range(5):
        pair.call("flash_erase", unit, BASE + 0x1C300, result=True)
    # Alternate bank states include interrupted copying and interrupted erasure.
    body = entry(121, b"first") + entry(21, b"model") + entry(121, b"second")
    other = entry(121, b"alternate")
    for first in (0, EMPTY, COPYING, COPIED, CURRENT, 0x12345678):
        for second in (EMPTY, COPYING, COPIED, CURRENT):
            for machine in pair.both:
                machine.prepare(first, second, b"" if first == EMPTY else body,
                                b"" if second == EMPTY else other)
            pair.call("vm_start", result=True, budget=500000)
            for key, length in ((0, 3), (21, 0), (21, 32), (121, 2), (121, 16), (128, 1)):
                pair.call("vm_read", key, BUFFER, length, result=True)
    # Observe the separate busy flag and mutex recursion depth on each
    # side of a nested record access, including an early invalid-key exit.
    for depth in (1, 2, 4):
        for _ in range(depth):
            pair.call("vm_enter")
        for key in (128, 21):
            pair.call("vm_read", key, BUFFER, 5, result=True)
        for _ in range(depth):
            pair.call("vm_leave")
    # A prefix read still checks bytes beyond the requested size. The
    # key and length share the third header byte even at an odd address.
    prefix = entry(21, b"x")
    long_body = bytes(range(256)) + bytes(range(35))
    for machine in pair.both:
        machine.prepare(CURRENT, EMPTY, prefix + entry(121, long_body))
    pair.call("vm_start", result=True, budget=500000)
    header = VM_DATA + 4 + len(prefix)
    for machine in pair.both:
        machine.write(header + 2, "B", (len(long_body) & 15) << 4 | 15)
    pair.call("vm_read", 121, BUFFER, 65535, result=True, budget=50000)
    for machine in pair.both:
        machine.store(header + 4 + len(long_body) - 1, b"!")
    pair.call("vm_read", 121, BUFFER, 3, result=True, budget=50000)
    # The spare bank can be pending, and a header can change after
    # indexing. Exercise the early return, reformat, and page boundaries.
    for length in (251, 252, 253, 512):
        latest = entry(21, bytes(i & 255 for i in range(length)))
        for machine in pair.both:
            machine.prepare(CURRENT, EMPTY, entry(121, b"model") + entry(21, b"old") + latest)
        pair.call("vm_start", result=True, budget=500000)
        for machine in pair.both:
            machine.write(controller("vm.banks[1].pending"), "H", 1)
        pair.call("vm_collect")
        for machine in pair.both:
            machine.write(controller("vm.banks[1].pending"), "H", 0)
        pair.call("vm_collect", budget=500000)
        for machine in pair.both:
            machine.write(VM_DATA + 4096 + 6, "H", 0xFFF0)
        pair.call("vm_collect", budget=500000)
    for capacity, alignment in ((1024, 1), (4096, 1), (8192, 1), (16384, 0), (32768, 1)):
        # Force collection by exceeding the threshold or leaving a bad tail.
        bank = min(capacity, 16384)//2
        old = entry(1, b"x"*(bank//3))
        large = entry(1, b"y"*(bank//4))
        for data in (body + b"\1!\0\0", old+old+large, entry(21, b"a"*300) + b"bad!"):
            for machine in pair.both:
                machine.prepare(CURRENT, EMPTY, data, capacity=capacity, alignment=alignment)
            pair.call("vm_start", result=True, budget=500000)
            for key in (1, 21, 121):
                pair.call("vm_read", key, BUFFER, 4096, result=True, budget=100000)
    # Only alignment code 1 selects page erases, strictly below 8 KiB.
    # The driver halves the clamped partition length, dropping an odd byte.
    for capacity, alignment in ((8191, 1), (8191, 2), (8191, 0x81), (8192, 1),
                                (8193, 1), (16383, 1), (16384, 1), (16385, 1)):
        for machine in pair.both:
            machine.prepare(CURRENT, capacity=capacity, alignment=alignment)
        pair.call("vm_start", result=True, budget=500000)
        bank = min(capacity, 16384) // 2
        require(pair.factory.read(controller("vm.banks[0].size"), "I") == (bank,) and
                pair.factory.read(controller("vm.banks[1]"), "2I") == (PARTITION + bank, bank),
                "VM bank geometry")
        pages = capacity < 8192 and alignment == 1
        require(pair.factory.read(controller("vm.open"), "B") == (1 | pages << 2,), "VM erase mode")

    # When the incoming active bit is set, the recovery write contains a
    # one in a full word before the selected bank changes.
    for first, second, bank in ((CURRENT, COPIED, 1), (COPIED, EMPTY, 0)):
        for machine in pair.both:
            machine.prepare(first, second)
            machine.write(controller("vm.open"), "B", 2)
        pair.call("vm_start", result=True, budget=500000)
        require(("program", PARTITION + bank * 4096, b"\1\0\0\0") in pair.factory.events,
                "Previous active bit in recovery marker")
        require(pair.factory.read(controller("vm.open"), "B") == (1 | bank << 1,), "Recovered bank")

    # A second open still issues the partition request before resetting.
    # The control driver sees a zeroed descriptor, even on a reused stack.
    # Eleven saved words and 32 bytes of locals put it at entry SP - 76.
    before = pair.factory.load(VM, size("VmState"))
    for machine in pair.both:
        def query(command, descriptor, *_, cpu=machine):
            require(command == 0x40045602 and descriptor == cpu.call_stack - 76,
                    "VM partition request")
            cpu.events.append(("partition", cpu.load(descriptor, 16)))

        machine.store(machine.call_stack - 76, b"?" * 76)
        machine.hook("flash_control", query)
        machine.hook("p33_reset",
                     lambda *_, cpu=machine: cpu.events.append(("reset",)))
    pair.call("vm_start", result=True)
    require(pair.factory.events == [("partition", bytes(16)), ("reset",)]
            and pair.factory.load(VM, size("VmState")) == before, "VM reopened")
    return pair.results()


def test_writes(elf, app):
    pair = StoragePair(elf, app, (*VM_WINDOWS, (at("heap_end"), 12), (at("free_list"), 8),
                                  (at("next_mode"), 4), (controller("mode"), 1)), Vm)
    rng = random.Random(0xD69E)
    for machine in pair.both:
        machine.start_stacks()
        machine.prepare()
    pair.call("vm_write", 121, BUFFER, 4, result=True)
    pair.call("vm_start", result=True, budget=500000)
    for key, length in ((128, 1), (127, 4096), (127, 4095), (121, 0)):
        pair.call("vm_write", key, BUFFER, length, result=True, budget=500000)

    for mode in (18, 19, 20):
        for machine in pair.both:
            machine.write(controller("mode"), "B", mode)
            machine.write(at("next_mode"), "I", 0xAABBCCDD)
        for action in (1, 1, 3):
            pair.call("records_save_mode", action, result=True, budget=100000)

    for i in range(100):
        key = rng.choice((1, 21, 117, 121, 125, 127))
        length = rng.choice((1, 3, 4, 16, 32, 240, 256, 257, 512))
        data = rng.randbytes(length)
        for machine in pair.both:
            machine.store(BUFFER, data)
        method = ("vm_write", "vm_write_dma", "records_write")[i % 3]
        pair.call(method, key, BUFFER, length, result=True, budget=500000)
        pair.call(method, key, BUFFER, length//2, result=True, budget=500000)
        pair.call("vm_read", key, BUFFER, 1024, result=True, budget=50000)

    # Only the header fits below the physical limit. The VM still advances
    # the index for both programming modes, then reads fail the CRC check.
    for method in ("vm_write", "vm_write_dma"):
        for machine in pair.both:
            machine.prepare(CURRENT)
            machine.write(controller("flash.limit"), "I", PARTITION + 8)
            machine.store(BUFFER, b"abc")
        pair.call("vm_start", result=True, budget=500000)
        pair.call(method, 121, BUFFER, 3, result=True, budget=50000)
        pair.call("vm_read", 121, BUFFER, 3, result=True)
    counts, seen = pair.results()
    calls, visited = bank_header(elf, app)
    counts.update(calls)
    seen.update(visited)
    for room in (1, 0):
        calls, visited = bank_limit(elf, app, room)
        counts.update(calls)
        seen.update(visited)
    return counts, seen


class RetainedPower(Vm):
    """Record the P33 reset request while power remains on for the return path."""

    def p33_access(self, op, address, value):
        if op == WRITE and address == 0xA0 and value & 16:
            cursor, = self.read(controller("vm.next"), "I")
            self.events.append(("reset", cursor))
            return
        super().p33_access(op, address, value)


def bank_header(elf, app):
    # A normal scan leaves the cursor four bytes beyond the bank marker.
    # Supply a pending spare erase and a cursor at the marker, then observe
    # the order of erase, reset request and programming with delayed reset.
    pair = StoragePair(elf, app, VM_WINDOWS, RetainedPower)
    for cpu in pair.both:
        cpu.start_stacks()
    for active in (0, 1):
        markers = (EMPTY, CURRENT) if active else (CURRENT, EMPTY)
        for cpu in pair.both:
            cpu.prepare(*markers)
        pair.call("vm_start", result=True, budget=500000)
        start = PARTITION + active * 4096
        spare = 1 - active
        pending = controller(f"vm.banks[{spare}].pending")
        body = b"data"
        for cpu in pair.both:
            require(cpu.read(controller("vm.next"), "I") == (start + 4,), "Empty VM bank")
            cpu.write(controller("vm.next"), "I", start)
            cpu.write(pending, "H", 1)
            cpu.store(VM_DATA + spare * 4096, b"old")
            cpu.store(BUFFER, body)
        written = pair.call("vm_write", 121, BUFFER, len(body), result=True, budget=500000)
        require(written == len(body), "VM write with delayed reset")
        for cpu in pair.both:
            require(cpu.events == [("erase", 200, PARTITION + spare * 4096), ("reset", start),
                                   ("program", start, entry(121, body)[:4]),
                                   ("program", start + 4, body)], "VM bank header access order")
            require(cpu.read(pending, "H") == (0,), "Clear pending erase")
            require(cpu.load(VM_DATA + spare * 4096, 4096) == b"\xff" * 4096, "Erase spare bank")
            require(cpu.read(controller("vm.next"), "I") == (start + 4 + written,),
                    "Advance VM cursor")
    return pair.results()


def bank_limit(elf, app, room):
    # One bank has a four-byte marker and the record has a four-byte header.
    data = bytes([0x5A]) * (4096 - 8 - room)
    pair = StoragePair(elf, app, VM_WINDOWS, RetainedPower)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.prepare()
        cpu.store(BUFFER, data)
    pair.call("vm_start", result=True, budget=500000)
    written = pair.call("vm_write", 127, BUFFER, len(data), result=True, budget=500000)
    require(written == len(data), "Fill the active VM bank")
    require(pair.factory.read(controller("vm.next"), "I") == (PARTITION + 4096 - room,),
            "VM cursor")
    before = pair.factory.load(VM_DATA, 8192)
    status = pair.call("vm_write", 121, BUFFER, 4, result=True, budget=500000)
    require(status == (-251 & 0xFFFFFFFF), "No room for another VM record")
    for cpu in pair.both:
        erased = [event[2] for event in cpu.events if event[0] == "erase"]
        require(erased == [PARTITION, PARTITION + 4096], "VM threshold and capacity collections")
        resets = [event[1] for event in cpu.events if event[0] == "reset"]
        require(resets == ([PARTITION + 4096] if not room else []), "Reset at the bank boundary")
        require(cpu.load(VM_DATA, 8192) == before, "Collection changed a full VM bank")

    # Rebuild the index from the retained banks on a fresh CPU.
    reboot = StoragePair(elf, app, VM_WINDOWS, Vm)
    for cpu, old in zip(reboot.both, pair.both):
        cpu.store(VM_DATA, old.load(VM_DATA, 8192))
    reboot.call("vm_start", result=True, budget=500000)
    length = reboot.call("vm_read", 127, BUFFER, len(data), result=True, budget=100000)
    require(length == len(data) and reboot.factory.load(BUFFER, length) == data,
            "Full bank record after reboot")
    absent = reboot.call("vm_read", 121, BUFFER, 4, result=True)
    require(absent == (-252 & 0xFFFFFFFF), "Rejected record appeared after reboot")
    counts, reached = pair.results()
    calls, seen = reboot.results()
    return counts + calls, reached | seen


def test_bus(elf, app):
    class StoredBus(SpiFlash, Bus, Vm):
        def __init__(self, **kwargs):
            super().__init__(mock_records=False, **kwargs)
            self.start_stacks()
            self.start()

    windows = (*VM_WINDOWS, (MODE, 4), (CONTROLLER, 260), (controller("bank_pending"), 92),
               (controller("select_enabled"), 600))
    pair = StoragePair(elf, app, windows, StoredBus)
    for group in (1, 2):
        for machine in pair.both:
            machine.prepare()
            machine.write(controller("pending_mode"), "I", 0)
        pair.call("vm_start", result=True, budget=500000)
        for frame in (packet(0x23, b"\x28\x72\x82"), packet(0x23, b"\x28\x72\x82"),
                      packet(0x23, b"\x28\x72\x85"), packet(0x20, bytes([group, 1])),
                      packet(0x22, b"\x02")):
            reply = [machine.transaction(frame) for machine in pair.both]
            require(reply[0] == reply[1] and pair.factory.io == pair.rebuilt.io
                    and pair.factory.cycles == pair.rebuilt.cycles,
                    "SPI during record update")
            pair.check("SPI to VM")
        require(pair.factory.events[-1] == ("reset",), "Missing reset request")

        # Reboot into fresh RAM with only the NOR banks retained.
        reboot = StoragePair(elf, app, VM_WINDOWS, Vm)
        for machine, old in zip(reboot.both, pair.both):
            machine.store(VM_DATA, old.load(VM_DATA, 8192))
        reboot.call("vm_start", result=True, budget=500000)
        model = bytes(16) + bytes([133]) + bytes(15)
        mode = bytes([0x53, 17 + group, 0, 1])
        for key, expected in ((21, model), (121, mode)):
            length = len(expected)
            result = reboot.call("records_read", key, BUFFER, length, result=True)
            require(result == length and reboot.factory.load(BUFFER, length) == expected,
                    f"Wrong record {key} on restart")
        pair.factory.visited.update(reboot.factory.visited)
        pair.counts.update(reboot.counts)
    return pair.results()
