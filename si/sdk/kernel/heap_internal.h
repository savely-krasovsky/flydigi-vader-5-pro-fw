#ifndef SI_HEAP_INTERNAL_H
#define SI_HEAP_INTERNAL_H

#include "kernel/fault.h"
#include "kernel/mmu.h"
#include <stddef.h>

/* The link occupies the first word of the payload while a block is free.
 * Keep one mapped header at each end of the virtual heap. */
typedef struct Block {
    unsigned size;
    struct Block *next;
} Block;

_Static_assert(sizeof(Block) == 8 && offsetof(Block, next) == 4, "heap block");

enum { ALLOCATED = 0x5a5a0000, HEADER = offsetof(Block, next) };

extern Block free_list;
extern Block *heap_end;
extern unsigned heap_available, heap_minimum;

static inline uintptr_t page_start(uintptr_t address)
{
    return address & ~(PAGE_SIZE - 1u);
}

static inline uintptr_t page_align(uintptr_t address)
{
    return page_start(address + PAGE_SIZE - 1);
}

static inline uintptr_t page_after(uintptr_t address)
{
    return page_start(address) + PAGE_SIZE;
}

static inline uintptr_t end_of(const Block *block)
{
    return (uintptr_t)block + block->size;
}

/* JieLi sbrk grows or releases whole pages at a specific virtual address. */
void *sbrk(void *base, int increment);

#endif
