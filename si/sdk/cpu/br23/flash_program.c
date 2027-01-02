#include "driver/flash.h"
#include "cpu/br23/flash_state.h"
#include "cpu/br23/nor_spi.h"
#include "system/os/os_api.h"

static int program_pages(const void *data, unsigned size, uint32_t offset, bool dma)
{
    if (offset + size > spi_flash.state.limit)
        return 0;
    os_mutex_pend(&spi_flash.lock, -1);
    const uint8_t *bytes = data;
    /* Finish the initial page before advancing in page-sized steps.
     * Even an empty request reaches the NOR driver once. */
    unsigned first = FLASH_PAGE_BYTES - offset % FLASH_PAGE_BYTES;
    if (first > size)
        first = size;
    nor_program(bytes, offset, first, dma);
    int remaining = (int)(size - first);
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
    os_mutex_post(&spi_flash.lock);
    return (int)size;
}

int norflash_write(struct device *device, const void *data, unsigned size, uint32_t offset)
{
    (void)device;
    return program_pages(data, size, offset, false);
}

int norflash_dma_write(struct device *device, const void *data, unsigned size, uint32_t offset)
{
    (void)device;
    return program_pages(data, size, offset, true);
}
