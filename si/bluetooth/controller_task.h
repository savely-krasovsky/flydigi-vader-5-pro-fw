#ifndef SI_CONTROLLER_TASK_H
#define SI_CONTROLLER_TASK_H

#include <stdbool.h>

void controller_launch(void);
bool controller_wait_ready(void);
void controller_task(void);

#endif
