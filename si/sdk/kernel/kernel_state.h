#ifndef SI_KERNEL_STATE_H
#define SI_KERNEL_STATE_H

#include "kernel/mmu.h"
#include "kernel/stack.h"
#include <stddef.h>

enum { PAGES_PER_WORD = 32 };

typedef struct {
    uint32_t *base;
    unsigned size;
} Reservation;

_Static_assert(sizeof(Reservation) == 8, "stack reservation");

typedef struct {
    uint32_t available[STACK_SLOTS];
    uintptr_t begin, end;
    unsigned bytes;
    uint16_t first, limit, capacity;
    Reservation slots[STACK_SLOTS];
    uint8_t used;
} Stacks;

_Static_assert(sizeof(Stacks) == 204 && offsetof(Stacks, first) == 72 &&
                   offsetof(Stacks, slots) == 80 && offsetof(Stacks, used) == 200,
               "task stacks");

_Static_assert(STACK_PAGES *PAGE_SIZE <= UINT16_MAX, "stack arena byte offsets");

extern Stacks stacks;
extern bool memory_ready;

#endif
