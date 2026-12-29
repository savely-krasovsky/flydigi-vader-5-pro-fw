/* A BR23 application with no gamepad, transport or storage policy. */
#include "driver/boot.h"
#include "driver/charger.h"
#include "driver/clock.h"
#include "driver/gpio.h"
#include "system/apps.h"
#include "system/init.h"

const ClockConfig board_clocks = {.crystal_hz = 24000000, .system_hz = 96000000};

/* This board waits for the kernel before it touches the pins. */
void board_early_init(void) {}

int board_boot_check(void)
{
    return 0;
}

void board_init(void)
{
    gpio_start();
}

/* The emulator can inspect the clock at startup and the last charger event. */
static volatile struct {
    int system_hz;
    ChargeEvent charge;
} readings;

void charger_notify(ChargeEvent code)
{
    readings.charge = code;
}

static int monitor_start(Application *app, AppState state, const Intent *intent)
{
    (void)app;
    (void)intent;
    if (state == APP_START)
        readings.system_hz = clock_lookup("sys");
    return 0;
}

static const ApplicationOps monitor_ops = {.transition = monitor_start};
REGISTER_APPLICATION(monitor) = {.state = APP_DESTROY, .name = "monitor", .ops = &monitor_ops};

void app_main(void)
{
    Intent start = {.name = monitor.name};
    application_submit(&start);
}
