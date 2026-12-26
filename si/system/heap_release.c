#include "system/heap_internal.h"
#include "system/interrupt.h"

/* Keep the free list in address order. Joining adjacent blocks can make
 * either header redundant. Its page can only be returned to the MMU if
 * no part of the adjacent allocation or the surviving header needs it. */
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

    if (page_start(first) != first)
        first = page_after(first);
    if (end_of(block) == (uintptr_t)next && next != heap.end) {
        uintptr_t next_end = end_of(next);
        block->size += next->size;
        block->next = next->next;
        if (page_start((uintptr_t)next) != page_start(next_end))
            limit = page_after((uintptr_t)next);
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

void free(void *allocation)
{
    heap_release(allocation);
}
