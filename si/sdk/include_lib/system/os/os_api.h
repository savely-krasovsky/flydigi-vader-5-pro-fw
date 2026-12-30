#ifndef SI_OS_API_H
#define SI_OS_API_H

#include <stdint.h>

int os_task_create(void (*entry)(void *), void *arg, uint8_t priority, uint32_t words,
                   int queue_bytes, const char *name);
int os_task_del(const char *name);
const char *os_current_task(void);

/* Sleep for scheduler ticks. Zero yields to another ready task. */
void os_time_dly(int time_tick);

/* Queue the type followed by argc words copied from argv. */
int os_taskq_post_type(const char *name, int type, int argc, int *argv);

#endif
