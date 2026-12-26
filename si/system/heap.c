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

static uintptr_t page_after(uintptr_t address)
{
    return page_start(address) + PAGE_SIZE;
}

static uintptr_t end_of(const Block *block)
{
    return (uintptr_t)block + block->size;
}

static void heap_init(void)
{
    uintptr_t start = mmu_origin() + STACK_PAGES * PAGE_SIZE;
    uintptr_t end = mmu_limit();
    Block *first = (Block *)mmu_map(start, PAGE_SIZE);
    mmu_map(end - PAGE_SIZE, PAGE_SIZE);
    free_list = (Block){0, first};
    heap.end = (Block *)(end - sizeof(Block));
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
    if (limit > first && mmu_map(first, limit - first) == MAP_FAILED)
        allocation_fault();

    previous->next = block->next;
    unsigned remainder = block->size - bytes;
    if (remainder >= sizeof(Block)) {
        if (page_start(split) == split && split != last && mmu_map(split, PAGE_SIZE) == MAP_FAILED)
            allocation_fault();
        Block *unused = (Block *)split;
        unused->size = remainder;
        unused->next = previous->next;
        previous->next = unused;
        block->size = bytes;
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
    uintptr_t limit = page_start(end_of(block));
    if (end_of(previous) == (uintptr_t)block) {
        if (page_start((uintptr_t)previous) != page_start((uintptr_t)block))
            first = page_start((uintptr_t)block);
        previous->size += block->size;
        block = previous;
    }

    if (next != heap.end && end_of(block) == (uintptr_t)next) {
        if (page_start((uintptr_t)next) != page_start(end_of(next)))
            limit = page_after((uintptr_t)next);
        block->size += next->size;
        block->next = next->next;
    } else {
        block->next = next;
    }
    if (limit > first)
        mmu_unmap(first, limit - first);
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
