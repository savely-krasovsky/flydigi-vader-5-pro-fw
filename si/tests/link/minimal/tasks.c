#include "kernel/task_config.h"

const TaskConfig task_configs[] = {
    {core_name, 1, 512, 128},
    {event_name, 7, 256, 0},
    {timer_name, 7, 256, 0},
    {NULL, 0, 0, 0},
};
