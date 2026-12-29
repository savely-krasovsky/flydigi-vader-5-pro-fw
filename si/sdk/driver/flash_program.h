#ifndef SI_FLASH_PROGRAM_H
#define SI_FLASH_PROGRAM_H

#include <stdbool.h>
#include <stdint.h>

/* The VM uses DMA only for record bodies. Headers, bank markers and
 * normal writes follow the same page split through the byte port. */
unsigned flash_program(const void *data, unsigned size, uint32_t offset, bool dma);

#endif
