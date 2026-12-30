#include "kernel/task_config.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "kernel/context.h"
#include "kernel/scheduler_port.h"
#include "kernel/scheduler_state.h"
#include "kernel/task.h"
#include "system/task.h"
#include <string.h>

const char core_name[] = "app_core";
const char event_name[] = "sys_event";
const char controller_name[] = "btctrler";
const char stack_name[] = "btstack";
const char timer_name[] = "systimer";
const char usb_msd_name[] = "usb_msd";
const char update_name[] = "dw_update";

const char *task_name(const char *name)
{
    const struct task_info *config = task_info_table;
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
    local_irq_enable();
    return name;
}

static void task_launch_failed(void)
{
    p33_soft_reset();
}

void task_launch(TaskEntry entry, const char *name)
{
    const struct task_info *config = task_info_table;
    while (config->name && strcmp(config->name, name) != 0)
        ++config;
    if (!config->name) {
        task_launch_failed();
        return;
    }
    if (task_spawn(entry, config->prio, config->stack_size, config->qsize, name))
        task_launch_failed();
}

int task_terminate(const char *name)
{
    return task_delete(name);
}
