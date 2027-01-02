#include "kernel/task_config.h"
#include "system/task.h"

const struct task_info task_info_table[] = {
    {.name = core_name, .prio = 1, .stack_size = 512, .qsize = 128},
    {.name = event_name, .prio = 7, .stack_size = 256, .qsize = 0},
    {.name = timer_name, .prio = 7, .stack_size = 256, .qsize = 0},
    {.name = NULL},
};
