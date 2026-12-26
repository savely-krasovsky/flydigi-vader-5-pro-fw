#include "system/heap_internal.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include <string.h>

Block free_list;
Heap heap;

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
