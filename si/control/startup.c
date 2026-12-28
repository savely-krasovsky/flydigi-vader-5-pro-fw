#include "control/startup.h"
#include "control/board_power.h"
#include "driver/gpio.h"
#include "driver/power.h"
#include "kernel/init.h"

int app_version_check(void)
{
    for (const VersionFunction *version = lib_version_begin; version < lib_version_end; ++version)
        (*version)(1);
    return 0;
}

void system_init(void)
{
    app_version_check();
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
