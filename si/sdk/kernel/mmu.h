#ifndef SI_MMU_H
#define SI_MMU_H

#include <stdbool.h>
#include <stdint.h>

enum { PAGE_SIZE = 128, VIRTUAL_BASE = 0x200000 };
#define MAP_FAILED UINTPTR_MAX

/* Soundbox supplies the TLB and manages the two physical RAM banks. */
void vmm_init_(uint8_t *table, unsigned bytes);
void *vmem_start(void);
void *vmem_end(void);
void *vmalloc_(void *base, unsigned size);
void vfree_(void *base, unsigned size);

/* The context switch works on whole, freshly mapped stack pages. */
uintptr_t mmu_extend(uintptr_t base, unsigned size);
void mmu_trim(uintptr_t base, unsigned size);
void mmu_move(uintptr_t destination, uintptr_t source, unsigned size);

#endif
