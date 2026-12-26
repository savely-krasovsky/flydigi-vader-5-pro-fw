#include "driver/nor.h"
#include "driver/flash.h"
#include "driver/flash_cache.h"
#include "driver/nor_bus.h"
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
