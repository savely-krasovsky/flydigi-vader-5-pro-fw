#include "apps/gamepad/include/app_action.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "apps/gamepad/user.h"
#include "kernel/task_config.h"
#include "system/app_core.h"

const char user_name[] = "user_main";
const char bt_main_name[] = "btmainstack";

const TaskConfig task_configs[] = {
    {core_name, 1, 512, 128},       {event_name, 7, 256, 0},
    {controller_name, 5, 512, 512}, {stack_name, 4, 1024, 768},
    {timer_name, 7, 256, 0},        {usb_msd_name, 3, 1024, 512},
    {user_name, 5, 1024, 768},      {bt_main_name, 5, 1280, 768},
    {update_name, 5, 256, 128},     {NULL, 0, 0, 0},
};

void app_main(void)
{
    struct intent intent;
    init_intent(&intent);
    intent.name = dongle_name;
    intent.action = ACTION_DONGLE;
    start_app(&intent);
}
