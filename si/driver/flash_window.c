#pragma code_seg(".ram_code.nor")

#include "driver/flash.h"
#include "driver/flash_cache.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"

const uint8_t *flash_address(uint32_t offset)
{
    const FlashMap *map = &controller.flash.map;
    return (const uint8_t *)(offset - map->physical + map->mapped);
}

enum { CACHE_ACCESS = 7u << 8 };

void flash_cache_drop(const void *address, unsigned length)
{
    unsigned saved = CACHE_CONTROL;
    CACHE_CONTROL &= ~CACHE_ACCESS;

    uintptr_t first = (uintptr_t)address & -CACHE_LINE;
    unsigned offset = (uintptr_t)address - first;
    if (offset && length > CACHE_LINE - offset)
        length += offset;
    uintptr_t end = first + ((length + CACHE_LINE - 1) & -CACHE_LINE);

    /* The scan includes both adjoining lines if they touch the interval. */
    volatile uint32_t *tag = CACHE_TAGS;
    for (unsigned set = 0; set < CACHE_SETS; set++) {
        for (uint8_t way = 0; way < CACHE_WAYS; ++way) {
            uintptr_t line = ((*tag & 0x1fff) << 12) + set * CACHE_LINE;
            if (line <= end && line + CACHE_LINE >= first)
                *tag = 0;
            ++tag;
        }
    }
    CACHE_CONTROL = saved;
}
