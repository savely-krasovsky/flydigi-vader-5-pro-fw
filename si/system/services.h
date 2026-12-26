#ifndef SI_SERVICES_H
#define SI_SERVICES_H

#include "system/task.h"

/* Task and controller calls whose implementations lie outside the link. */
void bluetooth_disconnect(void);
void task_post(const char *task, unsigned event, unsigned arg, unsigned value);

#endif
