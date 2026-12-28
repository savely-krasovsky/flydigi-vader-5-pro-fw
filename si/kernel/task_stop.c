#include "kernel/task_config.h"

int task_terminate(const char *name)
{
    int result = task_delete(name);
    return result;
}
