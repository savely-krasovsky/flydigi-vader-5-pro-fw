#ifndef SI_FLASH_PROGRAM_H
#define SI_FLASH_PROGRAM_H

#include "driver/flash.h"
#include "driver/nor.h"
#include "reconstruction/ram.h"

/* The VM uses DMA only for record bodies. Headers, bank markers and
 * normal writes follow the same page split through the byte port. */
static inline unsigned flash_program(const void *data, unsigned size, uint32_t offset, bool dma)
{
    if (offset + size > controller.flash.limit)
        return 0;
    mutex_lock(&controller.flash_lock, UINT32_MAX);
    const uint8_t *bytes = data;
    /* Finish the initial page before advancing in page-sized steps.
     * Even an empty request reaches the NOR driver once. */
    unsigned first = FLASH_PAGE_BYTES - offset % FLASH_PAGE_BYTES;
    if (first > size)
        first = size;
    nor_program(bytes, offset, first, dma);
    int remaining = size - first;
    bytes += first;
    offset += first;

    while (remaining) {
        int length = remaining;
        if (length >= FLASH_PAGE_BYTES)
            length = FLASH_PAGE_BYTES;
        nor_program(bytes, offset, length, dma);
        remaining -= length;
        offset += length;
        bytes += length;
    }
    mutex_unlock(&controller.flash_lock);
    return size;
}

#endif
