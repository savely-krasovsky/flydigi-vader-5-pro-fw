"""Read and recover VM records using only the two source-built images."""

import pytest

from addresses import at, field
from board import controller
from files import entry
from machine import ELF
from nor import PARTITION, VM_DATA
from storage import BUFFER
from vm import BUSY, COPIED, COPYING, CURRENT, EMPTY, VM, Vm

RECURSION, COUNT = field("Queue.recursion"), field("Queue.count")


@pytest.fixture
def si():
    return Vm(elf=ELF)


def start(si, *args, **kwargs):
    si.prepare(*args, **kwargs)
    assert si.call("vm_start", budget=500000) == 0


def test_blank(si):
    start(si)
    assert si.read(VM_DATA, "I") == (CURRENT,)
    assert si.read(controller("vm.next"), "IBB") == (PARTITION + 4, 80, 1)
    assert si.call("vm_read", 121, BUFFER, 32) == (-252) & 0xFFFFFFFF


def test_gamepad_vm_limit(si):
    start(si, CURRENT, capacity=32768)
    assert si.read(controller("vm.banks[0].size"), "I") == (8192,)
    assert si.read(controller("vm.banks[1].start"), "II") == (PARTITION + 8192, 8192)


def test_board_can_limit_vm_to_flash_pages(si):
    si.prepare(CURRENT, capacity=16384, alignment=1)
    si.write(at("vm_max_size_config"), "i", 4096)
    assert si.call("vm_start", budget=500000) == 0
    assert si.read(controller("vm.banks[1].start"), "II") == (PARTITION + 2048, 2048)
    assert si.read(controller("vm.open"), "B") == (5,)


@pytest.mark.parametrize("limit", [0, -1, 4096, 8193, 2 * 65536 + 1])
def test_invalid_vm_limit_keeps_flash_intact(si, limit):
    si.prepare(capacity=32768, alignment=255)
    si.write(at("vm_max_size_config"), "i", limit)
    closed = (-250) & 0xFFFFFFFF
    assert si.call("vm_start", budget=500000) == closed
    assert si.events == []
    for operation in ("vm_write", "vm_write_dma"):
        assert si.call(operation, 1, BUFFER, 1) == closed
        assert si.events == []


def test_vm_key_limit(si):
    si.start_stacks()
    start(si)
    si.store(BUFFER, b"x")
    assert si.call("syscfg_write", 127, BUFFER, 1, budget=50000) == 1
    assert si.load(VM_DATA + 4, 5) == entry(127, b"x")
    next_write = si.read(controller("vm.next"), "I")
    for key in (128, 255):
        assert si.call("vm_accept", key) == 0
        for operation in ("vm_read", "vm_write", "vm_write_dma"):
            assert si.call(operation, key, BUFFER, 1) == (-256) & 0xFFFFFFFF
            assert si.events == []
        assert si.call("syscfg_write", key, BUFFER, 1) == 0
        assert si.events == []
    assert si.read(controller("vm.next"), "I") == next_write


def test_recursive_access(si):
    start(si, CURRENT, EMPTY, entry(21, b"ready"))
    lock = controller("vm.lock")
    si.call("vm_enter")
    assert si.read(BUSY, "B") == (1,)
    assert si.read(lock + RECURSION, "I") == (1,)

    # The busy flag is separate from the recursive mutex. The nested
    # read clears it, but the caller still holds the outer lock.
    assert si.call("vm_read", 21, BUFFER, 5) == 5
    assert si.read(BUSY, "B") == (0,)
    assert si.read(lock + RECURSION, "I") == (1,)
    assert si.read(lock + COUNT, "I") == (0,)
    si.call("vm_leave")
    assert si.read(lock + RECURSION, "I") == (0,)
    assert si.read(lock + COUNT, "I") == (1,)


def test_last_wins(si):
    old = entry(21, b"xyz")
    start(si, CURRENT, EMPTY, old + entry(21, b"abcde"))
    assert si.read(controller("vm.offsets[21]"), "H") == (4 + len(old),)
    assert si.call("syscfg_read", 21, BUFFER, 3) == 3
    assert si.load(BUFFER, 3) == b"abc"


def test_prefix_validates_the_entire_record(si):
    body = bytes(range(256)) + bytes(range(35))
    start(si, CURRENT, EMPTY, entry(121, body))
    # The index has already selected the record. Changing the stored
    # key nibble must not change the 12-bit length.
    si.write(VM_DATA + 6, "B", (len(body) & 15) << 4 | 15)
    assert si.call("vm_read", 121, BUFFER, 65535, budget=50000) == len(body)
    assert si.load(BUFFER, len(body)) == body
    si.store(VM_DATA + 8 + len(body) - 1, b"!")
    si.store(BUFFER, b"abc")
    assert si.call("vm_read", 121, BUFFER, 3, budget=50000) == (-252) & 0xFFFFFFFF
    assert si.load(BUFFER, 3) == b"abc"


def test_dirty_tail(si):
    latest = entry(121, b"abcde")
    start(si, CURRENT, EMPTY, entry(121, b"old") + latest + b"bad!")
    assert si.load(VM_DATA, 4096) == b"\xff"*4096
    assert si.read(VM_DATA + 4096, "I") == (CURRENT,)
    assert si.load(VM_DATA + 4100, len(latest)) == latest
    assert si.read(controller("vm.next"), "IBB") == (PARTITION + 4100 + len(latest), 80, 3)


def test_collect_live_records_in_key_order(si):
    first = entry(21, bytes(range(256)) + b"!")
    second = entry(121, b"model")
    start(si, CURRENT, EMPTY, second + entry(21, b"old") + first)
    si.call("vm_collect", budget=500000)
    assert si.load(VM_DATA, 4096) == b"\xff"*4096
    assert si.load(VM_DATA + 4100, len(first+second)) == first+second
    marks = [int.from_bytes(event[2], "little") for event in si.events
             if event[:2] == ("program", PARTITION + 4096)]
    assert marks == [COPYING, COPIED, CURRENT]
    assert si.read(controller("vm.offsets[21]"), "H") == (4,)
    assert si.read(controller("vm.offsets[121]"), "H") == (4 + len(first),)


def test_collect_pending_spare_and_bad_length(si):
    start(si, CURRENT, EMPTY, entry(21, b"old"))
    si.write(controller("vm.banks[1].pending"), "H", 1)
    before = si.load(VM, 368)
    si.call("vm_collect")
    assert si.events == []
    assert si.load(VM, 368) == before
    # The indexed record now claims 4095 bytes. Neither bank can
    # hold that record plus its header, so collection formats both.
    si.write(controller("vm.banks[1].pending"), "H", 0)
    si.write(VM_DATA + 6, "H", 0xFFF0)
    si.call("vm_collect", budget=500000)
    assert si.read(VM_DATA, "I") == (CURRENT,)
    assert si.load(VM_DATA + 4, 8188) == b"\xff"*8188
    assert si.load(controller("vm.offsets"), 256) == bytes(256)
    assert si.read(controller("vm.next"), "I") == (PARTITION + 4,)


def test_identical_prefix(si):
    si.start_stacks()
    start(si)
    si.store(BUFFER, b"abcdef")
    assert si.call("vm_write", 121, BUFFER, 6, budget=50000) == 6
    next_write = si.read(controller("vm.next"), "I")
    assert si.call("vm_write", 121, BUFFER, 3, budget=50000) == 3
    assert si.events == []
    assert si.read(controller("vm.next"), "I") == next_write
    assert si.call("syscfg_read", 121, BUFFER, 6) == 6
    assert si.load(BUFFER, 6) == b"abcdef"


def test_dma_body_only(si):
    si.start_stacks()
    start(si)
    si.store(BUFFER, bytes(512))
    assert si.call("vm_write_dma", 125, BUFFER, 512, budget=50000) == 512
    assert ([op for op, *_ in si.events]
            == ["program", "program DMA", "program DMA", "program DMA"])
    assert si.load(VM_DATA + 4, 516) == entry(125, bytes(512))


def test_dma_body_rejected_after_header(si):
    si.start_stacks()
    start(si)
    si.write(controller("flash.limit"), "I", PARTITION + 8)
    si.store(BUFFER, b"abc")
    assert si.call("vm_write_dma", 121, BUFFER, 3, budget=50000) == 3
    assert si.events == [("program", PARTITION + 4, entry(121, b"abc")[:4])]
    assert si.read(controller("vm.offsets[121]"), "H") == (4,)
    assert si.read(controller("vm.next"), "I") == (PARTITION + 11,)
    assert si.call("vm_read", 121, BUFFER, 3) == (-252) & 0xFFFFFFFF
