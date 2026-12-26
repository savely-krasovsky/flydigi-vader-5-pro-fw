#ifndef SI_KERNEL_STATE_H
#define SI_KERNEL_STATE_H

#include "driver/mmu.h"
#include "system/mutex.h"
#include "system/stack.h"
#include <stddef.h>

enum { PAGES_PER_WORD = 32 };

/* Each set bit represents a free page. The second level has a bit for
 * each nonempty word so the allocator can take the highest page first. */
typedef struct {
    uint32_t available[PAGE_COUNT / PAGES_PER_WORD];
    uint32_t groups[2];
    uintptr_t begin, end;
    unsigned bytes;
    uint16_t first, limit, used, capacity;
} PagePool;

_Static_assert(sizeof(PagePool) == 220 && offsetof(PagePool, groups) == 192 &&
                   offsetof(PagePool, used) == 216,
               "physical RAM");

/* Generic mappings publish the low byte before updating the valid bit
 * in the high byte. Use byte accesses for these packed hardware tags.
 * The context switch replaces aligned entries as complete halfwords. */
typedef struct __attribute__((packed)) {
    uint16_t page : 13;
    uint16_t valid : 1;
    uint16_t reserved : 2;
} PageTag;

_Static_assert(sizeof(PageTag) == sizeof(uint16_t) && _Alignof(PageTag) == 1, "BR23 page tag");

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

extern PagePool page_pool;
extern PageTag *page_table;
extern Stacks stacks;
extern bool memory_ready;
extern Mutex crc_lock;

#endif
