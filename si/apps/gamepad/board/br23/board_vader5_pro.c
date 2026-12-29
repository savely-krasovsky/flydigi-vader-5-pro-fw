#include "board_config.h"
#include "apps/gamepad/board/br23/power.h"
#include "apps/gamepad/user_cfg.h"
#include "driver/adc.h"
#include "driver/boot.h"
#include "driver/charger_detect.h"
#include "driver/device.h"
#include "driver/gpio.h"
#include "driver/power.h"
#include "driver/regulator.h"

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
    regulator_select(TCFG_LOWPOWER_POWER_SEL);
}
