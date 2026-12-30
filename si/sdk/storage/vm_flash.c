#include "driver/flash.h"

/* SFC reports the requested length even when the NOR driver rejects a write. */
unsigned sfc_read(void *data, uint32_t offset, unsigned size)
{
    norflash_read(NULL, data, size, offset);
    return size;
}

unsigned sfc_write(const void *data, uint32_t offset, unsigned size)
{
    norflash_write(NULL, (void *)data, size, offset);
    return size;
}

unsigned sfc_dma_write(const void *data, uint32_t offset, unsigned size)
{
    norflash_dma_write(NULL, (void *)data, size, offset);
    return size;
}

static const uint32_t erase_masks[] = {0xffff0000, 0xfffff000, 0xffffff00};
static const unsigned erase_commands[] = {ERASE_BLOCK, ERASE_SECTOR, ERASE_PAGE};

uint8_t sfc_erase(EraseUnit unit, uint32_t offset)
{
    if (unit < FLASH_BLOCK || unit > FLASH_PAGE)
        return 0;
    norflash_ioctl(NULL, erase_commands[unit - 1], offset & erase_masks[unit - 1]);
    return 1;
}
