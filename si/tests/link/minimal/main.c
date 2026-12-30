/* A BR23 monitor with no gamepad or transport. */
#include "driver/boot.h"
#include "driver/charger.h"
#include "driver/clock.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/gpio.h"
#include "system/app_core.h"
#include "system/init.h"
#include "system/syscfg_id.h"

const char log_tag_const_i_CHARGE = 0;
const int config_asser = 0;
const char log_tag_const_i_P_MEM = 0;
const char log_tag_const_e_P_MEM = 0;
const int vm_max_size_config = 8 * 1024;
const struct btif_item btif_table[] = {{0, 0}};

const ClockConfig board_clocks = {.crystal_hz = 24000000, .system_hz = 96000000};

/* This board waits for the kernel before it touches the pins. */
void board_early_init(void) {}

int board_boot_check(void)
{
    return 0;
}

int app_chip_set_osc_cap(void)
{
    return 0;
}

void board_init(void)
{
    gpio_start();
}

/* The emulator can inspect the clock at startup and the last charger event. */
static volatile struct {
    int early_hz;
    int system_hz;
    int start_status;
    ChargeEvent charge;
    uint8_t input_power;
} readings = {.start_status = -1};

static int monitor_early_init(void)
{
    readings.early_hz = clk_get("sys");
    return 0;
}
early_initcall(monitor_early_init);

void charge_input_init(void)
{
    readings.input_power = 0;
}

void charge_input_power(uint8_t present)
{
    readings.input_power = present;
}

void charger_notify(ChargeEvent code)
{
    readings.charge = code;
}

static int monitor_start(struct application *app, enum app_state state, struct intent *intent)
{
    (void)app;
    (void)intent;
    if (state == APP_STA_START)
        readings.system_hz = clk_get("sys");
    return 0;
}

static const struct application_operation monitor_ops = {.state_machine = monitor_start};
REGISTER_APPLICATION(monitor) = {.state = APP_STA_DESTROY, .name = "monitor", .ops = &monitor_ops};

void app_main(void)
{
    struct intent start = {.name = monitor.name};
    readings.start_status = start_app(&start);
}
