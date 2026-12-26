#include "driver/nor.h"
#include "driver/flash.h"
#include "driver/flash_cache.h"
#include "driver/nor_bus.h"
#include "driver/nor_spi.h"
#include "reconstruction/ram.h"

const uint8_t *flash_address(uint32_t offset)
{
    FlashMap *map = &controller.flash.map;
    return (const uint8_t *)(map->mapped + offset - map->physical);
}

uint32_t flash_offset(const void *address)
{
    FlashMap *map = &controller.flash.map;
    return map->physical + (uintptr_t)address - map->mapped;
}

void nor_invalidate(uint32_t offset, unsigned length)
{
    nor_enter();
    /* The BR23 flush path issues the CPU trigger before scanning the tags. */
    __asm__ volatile("trigger" ::: "memory");
    flash_cache_drop(flash_address(offset), length);
    nor_leave(0);
}

unsigned nor_read(void *data, uint32_t offset, unsigned length)
{
    nor_enter();
    nor_read_data(data, offset, length, false);
    nor_leave(0);
    return length;
}

void nor_read_id(void)
{
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_select(false);
    nor_send_byte(0x9f);
    FlashState *flash = &controller.flash;
    flash->jedec_id = 0;
    for (unsigned i = 0; i < 3; i++)
        flash->jedec_id = (flash->jedec_id | nor_receive_byte()) << 8;
    nor_select(true);
    if (resume)
        nor_resume_continuous();
    flash->jedec_id >>= 8;
    nor_leave(0);
}
