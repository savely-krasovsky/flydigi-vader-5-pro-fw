#ifndef SI_MMU_H
#define SI_MMU_H

#include <stdbool.h>
#include <stdint.h>

enum { PAGE_SIZE = 128, PAGE_COUNT = 1536, VIRTUAL_BASE = 0x200000 };
#define MAP_FAILED UINTPTR_MAX

bool mmu_translated(void);

static inline uintptr_t mmu_origin(void)
{
    return mmu_translated() ? VIRTUAL_BASE : 0;
}

extern uintptr_t page_limit;

static inline uintptr_t mmu_limit(void)
{
    return page_limit;
}

void mmu_init(void);
void mmu_disable(void);
uintptr_t mmu_map(uintptr_t base, unsigned size);
void mmu_unmap(uintptr_t base, unsigned size);

/* The context switch works on whole, freshly mapped stack pages. */
uintptr_t mmu_extend(uintptr_t base, unsigned size);
void mmu_trim(uintptr_t base, unsigned size);
void mmu_move(uintptr_t destination, uintptr_t source, unsigned size);

#endif
