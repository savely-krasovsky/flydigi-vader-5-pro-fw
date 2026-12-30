#include "driver/boot.h"
#include "driver/cpu/br23/asm/efuse.h"
#include "base/state.h"
#include <string.h>

/* The loader handoff stays above the system stack, where reset does not clear
 * it. */
MODULE_STATE BootInfo boot_info __attribute__((section(".boot_info")));

const BootInfo *boot_state(void)
{
    return &boot_info;
}

void boot_set_handoff(const BootParameters *parameters, uint32_t size, uint8_t alignment)
{
    memcpy(&boot_info.map, &parameters->map, sizeof boot_info.map);
    boot_info.flash_size = size;
    boot_info.vm.alignment = alignment;
    boot_info.chip_id = parameters->chip_id;
    boot_info.trim = parameters->trim;
    memcpy(&boot_info.address, &parameters->address, sizeof boot_info.address);
}

void boot_set_records(uint32_t start, uint32_t size)
{
    boot_info.vm.start = start;
    boot_info.vm.size = size;
}

/* The loader packs the battery voltage and bandgap trim into one word. */
uint16_t get_vbat_trim(void)
{
    return boot_info.trim & 0x0f;
}

uint16_t get_vbg_trim(void)
{
    return (boot_info.trim >> 4) & 0x3f;
}
