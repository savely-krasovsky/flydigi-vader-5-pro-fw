#include "system/startup.h"
#include "system/init.h"
#include "driver/board_power.h"
#include "driver/gpio.h"
#include "driver/power.h"

int early_init(void)
{
    for (unsigned i = 0; i < EARLY_SERVICES; ++i)
        early_services[i](1);
    return 0;
}

void system_init(void)
{
    early_init();
    for (unsigned i = 0; i < SYSTEM_SERVICES; ++i)
        system_services[i]();
    for (unsigned i = 0; i < STORAGE_SERVICES; ++i)
        storage_services[i]();
}

void board_init(void)
{
    system_init();
    gpio_start();
    power_start();
    board_power_setup();
}
