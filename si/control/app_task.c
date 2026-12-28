#include "kernel/kernel.h"
#include "reconstruction/ram.h"
#include "kernel/init.h"
#include "driver/adc.h"
#include "driver/regulator.h"
#include "bluetooth/user_config.h"
#include "system/application.h"
#include "driver/device.h"
#include "control/startup.h"

void app_core(void)
{
    board_init();
    adc_start();
    user_config_load();
    devices_start();
    /* The board samples the charger flag even though both supply paths
     * select LDO15 in this configuration. */
    const volatile Controller *state = &controller;
    (void)state->charger_online;
    regulator_select(POWER_LDO15);

    for (const StartupFunction *service = initcall_begin; service < initcall_end; ++service)
        (*service)();
    for (const StartupFunction *service = module_initcall_begin; service < module_initcall_end;
         ++service)
        (*service)();
    for (const StartupFunction *service = late_initcall_begin; service < late_initcall_end;
         ++service)
        (*service)();
    application_start();

    TaskInbox inbox;
    for (;;)
        if (application_wait(&inbox.message) == MESSAGE_RECEIVED)
            application_message(&inbox.message);
}
