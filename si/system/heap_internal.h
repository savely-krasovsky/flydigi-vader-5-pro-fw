#ifndef SI_HEAP_INTERNAL_H
#define SI_HEAP_INTERNAL_H

#include "system/heap.h"
#include "system/fault.h"
#include "driver/mmu.h"
#include "system/stack.h"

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

extern Block free_list;
extern Heap heap;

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

/* The kernel grows the heap in pages. Zero requests the first page above
 * the stack arena. The upper sentinel requests the page below the limit
 * and returns its end address. Negative increments release whole pages. */
static inline uintptr_t heap_adjust(uintptr_t base, ptrdiff_t increment)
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

#endif
