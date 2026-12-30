#include "board_config.h"
#include "power.h"
#include "user_cfg.h"
#include "btctrler/radio_setup.h"
#include "driver/boot.h"
#include "driver/clock.h"
#include "driver/cpu/br23/asm/adc_api.h"
#include "driver/cpu/br23/asm/charge.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/devices.h"
#include "driver/gpio.h"
#include "driver/power.h"
#include "driver/regulator.h"

/* The two board callbacks precede the system timer and kernel tick. */
static void board_clock_stop(void) {}
static void board_clock_restart(void) {}
CLOCK_CRITICAL_HANDLE_REG(board, board_clock_stop, board_clock_restart);

/* The reset hooks do nothing on this board. GPIO and power wait for app_core. */
void board_early_init(void) {}

int board_boot_check(void)
{
    return 0;
}

int app_chip_set_osc_cap(void)
{
    bt_set_osc_cap(4, 4);
    return 0;
}

void board_init(void)
{
    gpio_start();
    power_start(&board_power);
    board_power_setup();
    adc_init();
    user_config_load();
    devices_start();

    /* Both supply paths select LDO15, but the board still reads the charger. */
    (void)get_charge_online_flag();
    regulator_select(TCFG_LOWPOWER_POWER_SEL);
}
