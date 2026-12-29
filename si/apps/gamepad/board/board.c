#include "apps/gamepad/board/power.h"
#include "bluetooth/user_config.h"
#include "driver/adc.h"
#include "driver/boot.h"
#include "driver/charger_detect.h"
#include "driver/device.h"
#include "driver/gpio.h"
#include "driver/power.h"
#include "driver/regulator.h"
#include "system/init.h"

/* The reset hooks do nothing on this board. GPIO and power wait for app_core. */
void board_early_init(void) {}

int board_boot_check(void)
{
    return 0;
}

void board_init(void)
{
    gpio_start();
    power_start(&board_power);
    board_power_setup();
    adc_start();
    user_config_load();
    devices_start();

    /* Both supply paths select LDO15, but the board still reads the charger. */
    (void)charger_online();
    regulator_select(POWER_LDO15);
}
