#include "driver/boot.h"

/* The loader handoff stays above the system stack, where reset does not clear
 * it. */
BootInfo boot_info __attribute__((section(".boot_info")));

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
