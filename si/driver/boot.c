#include "driver/boot.h"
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

/* No board-specific initialization or alternate boot path on this model. */
void board_early_init(void) {}

int board_boot_check(void)
{
    return 0;
}

uint16_t battery_trim(void)
{
    enum { BATTERY_TRIM_MASK = 15 };
    return boot_info.trim & BATTERY_TRIM_MASK;
}
