#include "driver/nor.h"
#include "driver/flash.h"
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
