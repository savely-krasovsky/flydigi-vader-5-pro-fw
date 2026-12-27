#include "system/heap_internal.h"
#include "system/interrupt.h"
#include "system/trace.h"
#include <string.h>

#pragma code_seg(".text.heap.allocate")
/* The high sentinel maps the last heap page. The allocator needs the
 * exclusive end of that page when it builds the terminal free node. */
static inline uintptr_t heap_request(uintptr_t base, unsigned bytes)
{
    if (base == UINTPTR_MAX)
        return (uintptr_t)((uint8_t *)heap_adjust(UINTPTR_MAX, bytes) + PAGE_SIZE);
    return heap_adjust(base, bytes);
}

static void heap_init(void)
{
    uintptr_t start = heap_request(0, PAGE_SIZE);
    uintptr_t end = heap_request(UINTPTR_MAX, PAGE_SIZE);
    Block *first = (Block *)start;
    free_list.next = first;
    free_list.size = 0;
    uintptr_t size = page_align(end - start);
    heap_end = (Block *)((start + size - sizeof(Block)) & ~(uintptr_t)(sizeof(uint32_t) - 1));
    heap_end->size = 0;
    heap_end->next = NULL;
    first->size = (uintptr_t)heap_end - start;
    first->next = heap_end;
    heap_available = heap_minimum = first->size;
}

/* Avoid leaving a header straddling two physical pages. Map payload pages
 * up to the split point, excluding pages with an existing free header. */
static void take_block(Block *previous, Block *block, unsigned bytes)
{
    uintptr_t start = (uintptr_t)previous->next;
    uintptr_t first = page_after(start);
    uintptr_t split = start + bytes;
    unsigned tail = PAGE_SIZE - (split % PAGE_SIZE);
    if (tail < sizeof(Block)) {
        bytes += tail;
        split = start + bytes;
    }
    uintptr_t limit = split;
    if (split % PAGE_SIZE) {
        uintptr_t boundary = page_start(split);
        limit = page_align(split);
        if (boundary == page_start(end_of(block)))
            limit = boundary;
    }
    ptrdiff_t needed = limit - first;
    if (needed > 0 && heap_request(first, needed) == MAP_FAILED)
        allocation_fault();

    previous->next = block->next;
    if (block->size - bytes >= sizeof(Block)) {
        Block *unused = (Block *)((uint8_t *)block + bytes);
        split = (uintptr_t)unused;
        if (!(split % PAGE_SIZE) && split != page_start(end_of(block)) &&
            heap_request(split, PAGE_SIZE) == MAP_FAILED)
            allocation_fault();
        unused->size = block->size - bytes;
        block->size = bytes;
        unused->next = previous->next;
        previous->next = unused;
    }
    heap_available -= block->size;
    if (heap_available < heap_minimum)
        heap_minimum = heap_available;
    block->size |= ALLOCATED;
}

void *heap_allocate(size_t bytes)
{
    critical_enter();
    if (!heap_end)
        heap_init();
    /* Even for a word-sized request SI advances to the next word after
     * the payload. A zero-length allocation still consumes a free node. */
    if (!(bytes & ALLOCATED)) {
        unsigned size = bytes + HEADER;
        size += sizeof(uint32_t) - size % sizeof(uint32_t);
        if (size && size <= heap_available) {
            Block *previous = &free_list;
            Block *block = free_list.next;
            while (block->size < size && block->next) {
                previous = block;
                block = block->next;
            }
            if (block != heap_end) {
                /* While free, the first payload word links the next block. */
                void *result = &previous->next->next;
                take_block(previous, block, size);
                interrupt_unlock();
                return result;
            }
        }
    }
    interrupt_unlock();
    return NULL;
}

#pragma code_seg()
void *heap_zero(size_t bytes)
{
    trace_caller();
    void *allocation = heap_allocate(bytes);
    if (allocation)
        memset(allocation, 0, bytes);
    return allocation;
}
