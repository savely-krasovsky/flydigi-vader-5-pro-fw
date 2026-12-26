#ifndef SI_TASK_CONFIG_H
#define SI_TASK_CONFIG_H

#include "system/task.h"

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
void task_launch_failed(void);
void task_launch(TaskEntry entry, const char *name);
void task_terminate(const char *name);

#endif
