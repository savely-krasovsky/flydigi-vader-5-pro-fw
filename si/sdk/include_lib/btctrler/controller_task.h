#ifndef SI_CONTROLLER_TASK_H
#define SI_CONTROLLER_TASK_H

#include <stdbool.h>

/* The rate of the system clock in Hz, which the radio counts microseconds with. */
void radio_set_clock(unsigned frequency);
void controller_launch(void);
bool controller_wait_ready(void);
void controller_task(void *arg);

#endif
