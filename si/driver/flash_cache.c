#include "driver/flash_cache.h"
#include "driver/br23.h"
#include "driver/sfc_bus.h"
#include "system/interrupt.h"
#include <string.h>

enum { CACHE_ENABLE = 1u << 8, CACHE_ACCESS = 7u << 8, WAY_SELECT = 3u << 12 };

static uint32_t *const tags = (uint32_t *)0xfc000;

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
    volatile uint32_t *tag = tags;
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

void flash_cache_configure(unsigned ways)
{
    critical_enter();
    sfc_stop();
    CACHE_CONTROL &= ~CACHE_ENABLE;
    memset(tags, 0, CACHE_SETS * sizeof(CacheSet));
    CACHE_CONTROL &= ~WAY_SELECT;
    CACHE_CONTROL |= ways << 12;
    CACHE_CONTROL |= CACHE_ENABLE;
    SFC->control |= SFC_ENABLE;
    interrupt_unlock();
}

void sfc_prepare_rom(void)
{
    enum { PERIPHERAL_DIVIDER = 3 };
    SYSTEM_DIVIDER = (SYSTEM_DIVIDER & ~(7u << 8)) | (PERIPHERAL_DIVIDER << 8);
    rom_sfc_suspend(0);
}
