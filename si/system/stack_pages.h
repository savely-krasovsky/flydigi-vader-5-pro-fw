#ifndef SI_STACK_PAGES_H
#define SI_STACK_PAGES_H

#include "system/stack.h"
#include "driver/mmu.h"

enum { GUARD_BYTE = 0x5a, GUARD_WORD = 0x5a5a5a5a };

/* The first page remains unmapped. Share only the whole pages below
 * the saved context, starting at the stack guard. */
static inline uintptr_t spare_begin(const uint32_t *base)
{
    return (uintptr_t)base + PAGE_SIZE;
}

static inline unsigned spare_size(Task *task, uintptr_t begin)
{
    uintptr_t pointer = (uintptr_t)task->stack_pointer;
    return (pointer & ~(PAGE_SIZE - 1u)) - begin;
}

#endif
