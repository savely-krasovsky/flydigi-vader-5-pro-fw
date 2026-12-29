#ifndef SI_OS_API_H
#define SI_OS_API_H

/* Sleep for scheduler ticks. Zero yields to another ready task. */
void os_time_dly(int time_tick);

#endif
