#include "kernel/task_config.h"
#include "driver/p33.h"
#include "kernel/context.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
#include <string.h>

typedef struct {
    const char *name;
    uint8_t priority;
    uint16_t stack_words, queue_bytes;
} TaskConfig;

_Static_assert(sizeof(TaskConfig) == 12 && offsetof(TaskConfig, stack_words) == 6 &&
                   offsetof(TaskConfig, queue_bytes) == 8,
               "task configuration");

const char core_name[] = "app_core";
const char event_name[] = "sys_event";
const char controller_name[] = "btctrler";
const char stack_name[] = "btstack";
const char timer_name[] = "systimer";
const char usb_msd_name[] = "usb_msd";
const char user_name[] = "user_main";
const char bt_main_name[] = "btmainstack";
const char update_name[] = "dw_update";

static const TaskConfig task_configs[] = {
    {core_name, 1, 512, 128},       {event_name, 7, 256, 0},
    {controller_name, 5, 512, 512}, {stack_name, 4, 1024, 768},
    {timer_name, 7, 256, 0},        {usb_msd_name, 3, 1024, 512},
    {user_name, 5, 1024, 768},      {bt_main_name, 5, 1280, 768},
    {update_name, 5, 256, 128},     {NULL, 0, 0, 0},
};

const char *task_name(const char *name)
{
    const TaskConfig *config = task_configs;
    const char *candidate;
    while ((candidate = config++->name))
        if (!strcmp(candidate, name))
            return candidate;
    return name;
}

KERNEL_RAM(core) const char *task_current_name(void)
{
    critical_enter();
    Task *task = task_current();
    if (!task)
        READ_CURRENT(task);
    /* Before the first task runs there is none. The name is then read from
     * address 8 in RAM, where it is empty. */
    uintptr_t address = (uintptr_t)task + offsetof(Task, name);
    const char *name = task_name((const char *)address);
    interrupt_unlock();
    return name;
}

static void task_launch_failed(void)
{
    p33_reset();
}

void task_launch(TaskEntry entry, const char *name)
{
    const TaskConfig *config = task_configs;
    while (config->name && strcmp(config->name, name) != 0)
        ++config;
    if (!config->name) {
        task_launch_failed();
        return;
    }
    if (task_spawn(entry, config->priority, config->stack_words, config->queue_bytes, name))
        task_launch_failed();
}

int task_terminate(const char *name)
{
    return task_delete(name);
}
