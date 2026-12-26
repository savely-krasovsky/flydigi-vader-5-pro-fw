#include "system/heap.h"
#include "system/fault.h"
#include "driver/mmu.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include "system/stack.h"
#include <string.h>

/* The link occupies the first word of the payload while a block is free.
 * Keep one mapped header at each end of the virtual heap. */
typedef struct Block {
    unsigned size;
    struct Block *next;
} Block;

typedef struct {
    Block *end;
    unsigned minimum, available;
} Heap;

_Static_assert(sizeof(Block) == 8 && offsetof(Block, next) == 4, "heap block");
_Static_assert(sizeof(Heap) == 12 && offsetof(Heap, available) == 8, "heap counters");

enum { ALLOCATED = 0x5a5a0000, HEADER = offsetof(Block, next) };

Block free_list;
Heap heap;

static uintptr_t page_start(uintptr_t address)
{
    return address & ~(PAGE_SIZE - 1u);
}

static uintptr_t page_align(uintptr_t address)
{
    return page_start(address + PAGE_SIZE - 1);
}

static uintptr_t page_after(uintptr_t address)
{
    return page_start(address) + PAGE_SIZE;
}

static uintptr_t end_of(const Block *block)
{
    return (uintptr_t)block + block->size;
}

/* The kernel grows the heap in pages. Zero requests the first page above
 * the stack arena. The upper sentinel requests the page below the limit
 * and returns its end address. Negative increments release whole pages. */
static uintptr_t heap_adjust(uintptr_t base, ptrdiff_t increment)
{
    if (increment % PAGE_SIZE)
        memory_layout_fault();
    if (base != UINTPTR_MAX && base % PAGE_SIZE)
        memory_layout_fault();
    if (increment <= 0) {
        mmu_unmap(base, -increment);
        return 0;
    }
    if ((intptr_t)base > 0)
        return mmu_map(base, increment);
    if (!base)
        return mmu_map(mmu_origin() + STACK_PAGES * PAGE_SIZE, increment);
    if (base == UINTPTR_MAX)
        return mmu_map(mmu_limit() - PAGE_SIZE, increment) + PAGE_SIZE;
    return MAP_FAILED;
}

static void heap_init(void)
{
    uintptr_t start = heap_adjust(0, PAGE_SIZE);
    uintptr_t end = heap_adjust(UINTPTR_MAX, PAGE_SIZE);
    Block *first = (Block *)start;
    free_list = (Block){0, first};
    uintptr_t size = page_align(end - start);
    heap.end = (Block *)((start + size - sizeof(Block)) & ~(uintptr_t)(sizeof(uint32_t) - 1));
    *heap.end = (Block){0, NULL};
    first->size = (uintptr_t)heap.end - start;
    first->next = heap.end;
    heap.available = heap.minimum = first->size;
}

/* Avoid leaving a header straddling two physical pages. Map payload pages
 * up to the split point, excluding pages with an existing free header. */
static void take_block(Block *previous, Block *block, unsigned bytes)
{
    uintptr_t split = (uintptr_t)block + bytes;
    unsigned tail = PAGE_SIZE - (split % PAGE_SIZE);
    if (tail < sizeof(Block)) {
        bytes += tail;
        split += tail;
    }
    uintptr_t first = page_after((uintptr_t)block);
    uintptr_t limit = page_start(split);
    uintptr_t last = page_start(end_of(block));
    if (limit != split && limit != last)
        limit += PAGE_SIZE;
    ptrdiff_t needed = limit - first;
    if (needed > 0 && heap_adjust(first, needed) == MAP_FAILED)
        allocation_fault();

    previous->next = block->next;
    if (block->size - bytes >= sizeof(Block)) {
        if (page_start(split) == split && split != last &&
            heap_adjust(split, PAGE_SIZE) == MAP_FAILED)
            allocation_fault();
        Block *unused = (Block *)split;
        unused->size = block->size - bytes;
        block->size = bytes;
        unused->next = previous->next;
        previous->next = unused;
    }
    heap.available -= block->size;
    if (heap.available < heap.minimum)
        heap.minimum = heap.available;
    block->size |= ALLOCATED;
}

void *heap_allocate(size_t bytes)
{
    critical_enter();
    if (!heap.end)
        heap_init();
    /* Even for a word-sized request SI advances to the next word after
     * the payload. A zero-length allocation still consumes a free node. */
    unsigned size = bytes + HEADER + sizeof(uint32_t) - bytes % sizeof(uint32_t);
    void *result = NULL;
    if (!(bytes & ALLOCATED) && size <= heap.available) {
        Block *previous = &free_list;
        while (previous->next != heap.end && previous->next->size < size)
            previous = previous->next;
        Block *block = previous->next;
        if (block != heap.end) {
            take_block(previous, block, size);
            result = &block->next;
        }
    }
    interrupt_unlock();
    return result;
}

void heap_release(void *allocation)
{
    if (!allocation)
        return;
    Block *block = (Block *)((uint8_t *)allocation - HEADER);
    block->size &= ~ALLOCATED;
    critical_enter();
    heap.available += block->size;
    Block *previous = &free_list;
    while ((uintptr_t)previous->next < (uintptr_t)block)
        previous = previous->next;
    Block *next = previous->next;

    uintptr_t first = page_after((uintptr_t)block);
    uintptr_t limit = end_of(block);
    if (end_of(previous) == (uintptr_t)block) {
        previous->size += block->size;
        first = (uintptr_t)block;
        if (page_start((uintptr_t)previous) != page_start(first))
            first = page_start(first);
        block = previous;
    }

    first = page_align(first);
    if (end_of(block) == (uintptr_t)next && next != heap.end) {
        if (page_start((uintptr_t)next) != page_start(end_of(next)))
            limit = page_after((uintptr_t)next);
        block->size += next->size;
        block->next = next->next;
    } else {
        block->next = next;
    }
    ptrdiff_t spare = page_start(limit) - first;
    if (spare > 0)
        heap_adjust(first, -spare);
    if (previous != block)
        previous->next = block;
    interrupt_unlock();
}

void *heap_zero(size_t bytes)
{
    trace_caller();
    void *allocation = heap_allocate(bytes);
    if (allocation)
        memset(allocation, 0, bytes);
    return allocation;
}

void *malloc(size_t bytes)
{
    trace_caller();
    return heap_allocate(bytes);
}

void free(void *allocation)
{
    heap_release(allocation);
}
