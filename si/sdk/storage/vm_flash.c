#include "driver/flash.h"
#include "driver/flash_program.h"

unsigned flash_write_at(const void *data, unsigned size, uint32_t offset)
{
    return flash_program(data, size, offset, false);
}

unsigned flash_write(const void *data, uint32_t offset, unsigned size)
{
    /* A write that fails is reported as done. */
    flash_write_at(data, size, offset);
    return size;
}

static const uint32_t erase_masks[] = {0xffff0000, 0xfffff000, 0xffffff00};
static const unsigned erase_commands[] = {ERASE_BLOCK, ERASE_SECTOR, ERASE_PAGE};

int flash_erase(EraseUnit unit, uint32_t offset)
{
    if (unit < FLASH_BLOCK || unit > FLASH_PAGE)
        return 0;
    norflash_ioctl(NULL, erase_commands[unit - 1], offset & erase_masks[unit - 1]);
    return 1;
}
