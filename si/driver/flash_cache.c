#include "driver/flash_cache.h"
#include "driver/br23.h"
#include "driver/sfc_bus.h"
#include "system/interrupt.h"
#include <string.h>

enum { CACHE_ENABLE = 1u << 8, WAY_SELECT = 3u << 12 };

void flash_cache_configure(unsigned ways)
{
    critical_enter();
    sfc_stop();
    CACHE_CONTROL &= ~CACHE_ENABLE;
    memset(CACHE_TAGS, 0, CACHE_SETS * sizeof(CacheSet));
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
