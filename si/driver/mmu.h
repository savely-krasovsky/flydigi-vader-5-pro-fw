#ifndef SI_MMU_H
#define SI_MMU_H

#include <stdint.h>

enum { PAGE_SIZE = 128, PAGE_COUNT = 1536, VIRTUAL_BASE = 0x200000 };
#define MAP_FAILED UINTPTR_MAX

void mmu_init(void);
uintptr_t mmu_origin(void);
uintptr_t mmu_limit(void);
void mmu_disable(void);
uintptr_t mmu_map(uintptr_t base, unsigned size);
void mmu_unmap(uintptr_t base, unsigned size);

/* The context switch works on whole, freshly mapped stack pages. */
uintptr_t mmu_extend(uintptr_t base, unsigned size);
void mmu_trim(uintptr_t base, unsigned size);
void mmu_move(uintptr_t destination, uintptr_t source, unsigned size);
uint8_t leading_zeros(unsigned value);

#endif
