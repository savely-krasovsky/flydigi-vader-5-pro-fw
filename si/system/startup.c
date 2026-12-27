#include "system/startup.h"
#include "system/init.h"
#include "driver/board_power.h"
#include "driver/gpio.h"
#include "driver/power.h"

int early_init(void)
{
    for (const EarlyFunction *service = early_services; service < early_services_end; ++service)
        (*service)(1);
    return 0;
}

void system_init(void)
{
    early_init();
    for (const StartupFunction *service = system_services; service < system_services_end; ++service)
        (*service)();
    for (const StartupFunction *service = storage_services; service < storage_services_end;
         ++service)
        (*service)();
}

void board_init(void)
{
    system_init();
    gpio_start();
    power_start();
    board_power_setup();
}
