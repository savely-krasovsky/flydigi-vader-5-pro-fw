#include "kernel/heap.h"
#include "kernel/heap_internal.h"
#include "kernel/interrupt.h"
#include "kernel/trace.h"
#include <string.h>

/* The high sentinel maps the last heap page. The allocator needs the
 * exclusive end of that page when it builds the terminal free node. */
static inline uintptr_t heap_request(uintptr_t base, unsigned bytes)
{
    if (base == UINTPTR_MAX)
        return (uintptr_t)((uint8_t *)heap_adjust(UINTPTR_MAX, (ptrdiff_t)bytes) + PAGE_SIZE);
    return heap_adjust(base, (ptrdiff_t)bytes);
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
    ptrdiff_t needed = (ptrdiff_t)(limit - first);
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
    /* A request that fills its last word gets one more. One of zero bytes
     * still takes a block. */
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
                void *result = (uint8_t *)previous->next + HEADER;
                take_block(previous, block, size);
                local_irq_enable();
                return result;
            }
        }
    }
    local_irq_enable();
    return NULL;
}

void *heap_zero(size_t bytes)
{
    trace_caller();
    void *allocation = heap_allocate(bytes);
    if (allocation)
        memset(allocation, 0, bytes);
    return allocation;
}

/* Append the next free block to this one of the given size. Returns the end of
 * the memory that no header needs any more, limit if the header of the next
 * block stays or shares its page with the end of that block. */
static uintptr_t join_next(Block *block, Block *next, unsigned bytes, uintptr_t limit)
{
    if (next == heap_end) {
        block->next = next;
        return limit;
    }
    uintptr_t next_end = end_of(next);
    block->size = bytes + next->size;
    block->next = next->next;
    /* The low bits are offsets in a page. */
    const uintptr_t boundary = page_after((uintptr_t)next);
    if (((uintptr_t)next ^ next_end) > PAGE_SIZE - 1)
        limit = boundary;
    return limit;
}

/* The free list is in the order of the addresses. When adjacent blocks join,
 * one or two headers go away. Their page returns to the MMU if no part of the
 * next allocation or of the header that stays is in it. */
void heap_release(void *allocation)
{
    if (!allocation)
        return;
    Block *block = (Block *)((uint8_t *)allocation - HEADER);
    block->size &= ~ALLOCATED;
    critical_enter();
    unsigned bytes = block->size;
    heap_available += bytes;
    Block *previous = &free_list;
    while ((uintptr_t)previous->next < (uintptr_t)block)
        previous = previous->next;
    Block *next = previous->next;

    uintptr_t first = page_after((uintptr_t)block);
    uintptr_t limit = (uintptr_t)block + bytes;
    if (end_of(previous) == (uintptr_t)block) {
        previous->size += bytes;
        bytes = previous->size;
        first = (uintptr_t)block;
        if (page_start(first) != page_start((uintptr_t)previous))
            first = page_start(first);
        block = previous;
    }

    if (first % PAGE_SIZE)
        first = page_align(first);
    if ((uintptr_t)block + bytes == (uintptr_t)next)
        limit = join_next(block, next, bytes, limit);
    else
        block->next = next;
    ptrdiff_t spare = (ptrdiff_t)(page_start(limit) - first);
    if (spare > 0)
        heap_adjust(first, -spare);
    if (previous != block)
        previous->next = block;
    local_irq_enable();
}

void free(void *allocation)
{
    heap_release(allocation);
}

void *malloc(size_t bytes)
{
    trace_caller();
    return heap_allocate(bytes);
}
