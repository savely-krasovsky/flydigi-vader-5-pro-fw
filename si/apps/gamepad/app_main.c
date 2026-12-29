#include "apps/gamepad/include/app_action.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "apps/gamepad/user.h"
#include "kernel/task_config.h"
#include "system/app_core.h"
#include "system/task.h"

const char user_name[] = "user_main";
const char bt_main_name[] = "btmainstack";

const struct task_info task_info_table[] = {
    {.name = core_name, .prio = 1, .stack_size = 512, .qsize = 128},
    {.name = event_name, .prio = 7, .stack_size = 256, .qsize = 0},
    {.name = controller_name, .prio = 5, .stack_size = 512, .qsize = 512},
    {.name = stack_name, .prio = 4, .stack_size = 1024, .qsize = 768},
    {.name = timer_name, .prio = 7, .stack_size = 256, .qsize = 0},
    {.name = usb_msd_name, .prio = 3, .stack_size = 1024, .qsize = 512},
    {.name = user_name, .prio = 5, .stack_size = 1024, .qsize = 768},
    {.name = bt_main_name, .prio = 5, .stack_size = 1280, .qsize = 768},
    {.name = update_name, .prio = 5, .stack_size = 256, .qsize = 128},
    {.name = NULL},
};

void app_main(void)
{
    /* Older init_intent macros leave exdata uninitialized. */
    struct intent intent = {.name = dongle_name, .action = ACTION_DONGLE};
    start_app(&intent);
}
