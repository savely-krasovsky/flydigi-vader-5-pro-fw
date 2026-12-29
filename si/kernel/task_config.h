#ifndef SI_TASK_CONFIG_H
#define SI_TASK_CONFIG_H

#include "kernel/task.h"

typedef struct {
    const char *name;
    uint8_t priority;
    uint16_t stack_words, queue_bytes;
} TaskConfig;

_Static_assert(sizeof(TaskConfig) == 12 && offsetof(TaskConfig, stack_words) == 6 &&
                   offsetof(TaskConfig, queue_bytes) == 8,
               "task configuration");

/* Each application ends its task table with a null name. */
extern const TaskConfig task_configs[];

extern const char core_name[];
extern const char event_name[];
extern const char user_name[];
extern const char controller_name[];
extern const char stack_name[];
extern const char timer_name[];
extern const char bt_main_name[];
extern const char usb_msd_name[];
extern const char update_name[];

const char *task_name(const char *name);
const char *task_current_name(void);
void task_launch(TaskEntry entry, const char *name);
int task_terminate(const char *name);

#endif
