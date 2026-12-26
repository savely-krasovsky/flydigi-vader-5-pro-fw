#include "system/kernel.h"
#include "driver/adc.h"
#include "driver/regulator.h"
#include "storage/user_config.h"
#include "system/application.h"
#include "system/device.h"
#include "system/startup.h"

void app_core(void)
{
    board_init();
    adc_start();
    user_config_load();
    devices_start();
    regulator_select(POWER_LDO15);
    application_start();

    /* The SDK application task allocates a 32-word receive buffer.
     * The message dispatcher consumes the typed prefix. */
    union {
        uint32_t words[32];
        Message message;
    } inbox;
    for (;;)
        if (task_wait(&inbox.message) == MESSAGE_RECEIVED)
            application_message(&inbox.message);
}
