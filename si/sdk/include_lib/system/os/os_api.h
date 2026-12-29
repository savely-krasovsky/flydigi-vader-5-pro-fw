#ifndef SI_OS_API_H
#define SI_OS_API_H

/* Sleep for scheduler ticks. Zero yields to another ready task. */
void os_time_dly(int time_tick);

/* Queue the type followed by argc words copied from argv. */
int os_taskq_post_type(const char *name, int type, int argc, int *argv);

#endif
