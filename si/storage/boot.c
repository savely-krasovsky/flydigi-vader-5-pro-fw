#include "driver/boot.h"
#include "storage/sdfile.h"
#include <string.h>

void boot_accept(const BootParameters *parameters)
{
    memcpy(&boot_info.map, &parameters->map, sizeof boot_info.map);
    boot_info.flash_size = parameters->image->size;
    boot_info.vm.alignment = parameters->image->alignment;
    boot_info.chip_id = parameters->chip_id;
    boot_info.trim = parameters->trim;
    memcpy(&boot_info.address, &parameters->address, sizeof boot_info.address);
}

/* No board-specific initialization or alternate boot path on this model. */
void board_early_init(void) {}

int board_boot_check(void)
{
    return 0;
}

uint16_t battery_trim(void)
{
    return boot_info.trim & 15;
}
