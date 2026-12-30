#include "driver/cpu/br23/asm/efuse.h"
#include "driver/boot.h"

extern BootInfo boot_info;

/* The loader packs the battery voltage and bandgap trim into one word. */
uint16_t get_vbat_trim(void)
{
    return boot_info.trim & 0x0f;
}

uint16_t get_vbg_trim(void)
{
    return (boot_info.trim >> 4) & 0x3f;
}
