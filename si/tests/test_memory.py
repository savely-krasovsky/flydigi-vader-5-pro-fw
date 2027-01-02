"""Run the physical page allocator with no reference image."""

import pytest

from addresses import at, field, size
from kernel import RUNNING, SELECTED, TASKS
from memory import BASE, MMU, PAGE, POOL, STACKS, TABLE, VALID, Memory, Stacks


@pytest.fixture
def si(elf):
    machine = Memory(elf=elf)
    machine.start_mmu()
    return machine


@pytest.fixture
def stacks(elf):
    machine = Stacks(elf=elf)
    machine.start_stacks()
    return machine


def test_pool_excludes_vectors_and_table(si):
    assert si.read(at("physics_mem", "begin"), "3I4H") == (
        0x11C00, 0x2FF80, 0x1D680, 568, 1535, 0, 941)
    bits = int.from_bytes(si.load(POOL, 192), "little")
    available = {i for i in range(1536) if bits >> i & 1}
    assert available == set(range(568, 1406)) | set(range(1432, 1535))
    assert si.regs[MMU] == 1
    assert si.cpu.peek(TABLE, 3072) == bytes(3072)


def test_heap_boundaries(si):
    # The first 480 pages belong to task stacks. At the other end sbrk
    # returns the byte past the last page.
    first = si.call("sbrk", 0, PAGE)
    end = si.call("sbrk", 0xFFFFFFFF, PAGE)
    assert (first, end) == (BASE + 480 * PAGE, BASE + 1536 * PAGE)
    assert si.read(at("physics_mem", "used"), "H") == (2,)
    for address in (end - PAGE, first):
        assert si.call("sbrk", address, -PAGE) == 0
    assert si.read(at("physics_mem", "used"), "H") == (0,)


def test_startup_preserves_active_pages(si):
    si.call("vmalloc_", BASE, PAGE)
    mapped, = si.read(TABLE, "H")
    assert mapped & VALID
    si.writes.clear()
    si.start_mmu()
    assert si.writes == []
    assert si.read(TABLE, "H") == (mapped,)
    assert si.read(at("physics_mem", "used"), "H") == (1,)


def test_tag_updates_and_stack_prefix(si):
    si.write(TABLE, "H", 0xC123)
    si.call("vmalloc_", BASE, PAGE)
    assert si.read(TABLE, "H") == (0xC000 | VALID | 1534,)
    si.call("vfree_", BASE, PAGE)
    assert si.read(TABLE, "H") == (0xC000 | 1534,)

    # An invalid tag stops the stack cursor even when more pages follow.
    si.call("mmu_extend", BASE + PAGE, PAGE)
    si.call("mmu_trim", BASE, 2 * PAGE)
    assert si.read(TABLE, "2H") == (0xC000 | 1534, VALID | 1534)
    si.call("mmu_trim", BASE + PAGE, PAGE)
    si.call("mmu_extend", BASE, PAGE)
    assert si.read(TABLE, "2H") == (VALID | 1534, 0)
    si.call("mmu_trim", BASE, PAGE)
    assert si.read(at("physics_mem", "used"), "H") == (0,)


def test_lowest_group_and_reuse(si):
    assert si.call("vmalloc_", BASE, 0) == 0xFFFFFFFF
    si.call("vmalloc_", BASE, 941 * PAGE, budget=200000)
    assert si.read(at("physics_mem", "used"), "H") == (941,)
    assert si.read(TABLE, "H") == (VALID | 1534,)
    assert si.read(TABLE + 940 * 2, "H") == (VALID | 568,)
    si.call("vfree_", BASE, 941 * PAGE, budget=200000)
    assert si.read(at("physics_mem", "used"), "H") == (0,)
    assert si.read(TABLE, "H") == (1534,)
    si.call("mmu_extend", BASE + PAGE, PAGE + 1)
    assert si.read(TABLE + 2, "2H") == (VALID | 1534, VALID | 1533)
    si.call("mmu_move", BASE, BASE + PAGE, PAGE)
    assert si.read(TABLE, "2H") == (VALID | 1534, 0)
    si.call("mmu_trim", BASE, PAGE)
    assert si.read(TABLE, "H") == (0,)
    assert si.read(at("physics_mem", "used"), "H") == (1,)


def test_top_page_and_entry(stacks):
    base = stacks.call("pvPortVMallocStack", 8 * PAGE)
    assert base == BASE
    assert stacks.read(at("physics_mem", "used"), "H") == (1,)
    assert stacks.cpu.peek(TABLE, 14) == bytes(14)
    entry = 0x1E00122
    top = base + 8 * PAGE
    pointer = stacks.call("pxPortInitialiseStack", top - 4, entry, 0)
    assert pointer == top - 76
    frame = stacks.read(stacks.physical(pointer), "19I")
    assert frame[:4] == (entry, 0x5555AAA3, 0, 0)
    assert frame[4:] == tuple(int(f"{i:02}" * 4, 16) for i in range(1, 16))
    stacks.call("vPortVFreeStack", base)
    assert stacks.read(at("physics_mem", "used"), "H") == (0,)


def test_first_fit_across_bitmap_words(stacks):
    # Leave a one-page gap and a four-page gap across the word boundary.
    bases = [stacks.call("pvPortVMallocStack", pages * PAGE) for pages in (1, 30, 4, 3)]
    for index in (0, 2):
        stacks.call("vPortVFreeStack", bases[index])
    assert stacks.call("pvPortVMallocStack", 4 * PAGE) == BASE + 31 * PAGE
    assert stacks.call("pvPortVMallocStack", PAGE) == BASE
    assert stacks.read(STACKS, "2I") == (0, 0xFFFFFFC0)
    assert stacks.read(at("stacks", "used"), "B") == (4,)
    assert stacks.read(at("physics_mem", "used"), "H") == (4,)


def test_spare_pages_follow_running_task(stacks):
    for i, pages in enumerate((6, 10)):
        base = stacks.call("pvPortVMallocStack", pages * PAGE)
        pointer = stacks.call("pxPortInitialiseStack", base + pages * PAGE - 4, 0x1E00200, 0)
        task = TASKS + size("Task") * i
        stacks.write(task, "I", pointer)
        stacks.write(task + field("Task.stack"), "I", base)
    stacks.call("stack_activate", TASKS)
    spare = stacks.physical(BASE + PAGE)
    assert stacks.read(spare, "I") == (0x5A5A5A5A,)
    stacks.write(RUNNING, "I", TASKS)
    stacks.write(SELECTED, "I", TASKS + size("Task"))
    stacks.call("stack_switch")
    assert stacks.read(RUNNING, "I") == (TASKS + size("Task"),)
    assert stacks.physical(BASE + 7 * PAGE) == spare
    assert stacks.read(at("physics_mem", "used"), "H") == (10,)
    assert stacks.cpu.peek(TABLE, 10) == bytes(10)


def test_zero_size_and_rounding(stacks):
    base = 0x20F000
    empty = stacks.call("malloc", 0)
    small = stacks.call("malloc", 4)
    assert (empty, small) == (base + 4, base + 12)
    assert stacks.read(small - 4, "I") == (0x5A5A000C,)
    assert stacks.call("malloc", 0x5A5A0000) == 0


def test_coalescing_and_zero_fill(stacks):
    blocks = [stacks.call("malloc", length) for length in (44, 512, 122, 127)]
    stacks.store(blocks[1], b"\xFF" * 512)
    stacks.call("free", blocks[1])
    assert stacks.call("zalloc", 512) == blocks[1]
    assert stacks.load(blocks[1], 512) == bytes(512)
    for index in (0, 2, 3, 1):
        stacks.call("free", blocks[index])
    assert stacks.read(at("heap_available"), "I") == (0x20FF8,)
    assert stacks.read(at("physics_mem", "used"), "H") == (2,)
    assert stacks.read(0x20F000, "II") == (0x20FF8, 0x22FFF8)
