#include "system/heap_internal.h"
#include "system/interrupt.h"

#pragma code_seg(".text.heap.release")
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
    unsigned bytes = block->size;
    heap_available += bytes;
    Block *previous = &free_list;
    while ((uintptr_t)previous->next < (uintptr_t)block)
        previous = previous->next;
    Block *next = previous->next;

    uintptr_t first = page_after((uintptr_t)block);
    uintptr_t limit = (uintptr_t)block + bytes;
    if ((uint8_t *)previous + previous->size == (uint8_t *)block) {
        previous->size += bytes;
        bytes = previous->size;
        first = (uintptr_t)block;
        if (page_start(first) != page_start((uintptr_t)previous))
            first = page_start(first);
        block = previous;
    }

    if (first % PAGE_SIZE)
        first = page_align(first);
    if ((uint8_t *)block + bytes == (uint8_t *)next) {
        if (next == heap_end)
            block->next = next;
        else {
            uintptr_t next_end = end_of(next);
            block->size = bytes + next->size;
            block->next = next->next;
            /* If the next block crosses a page, the page holding its old
             * header can be returned too. The low bits are offsets within it. */
            const uintptr_t boundary = page_after((uintptr_t)next);
            if (((uintptr_t)next ^ next_end) > PAGE_SIZE - 1)
                limit = boundary;
        }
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
