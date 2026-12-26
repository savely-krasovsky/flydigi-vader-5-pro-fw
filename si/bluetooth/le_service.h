#ifndef SI_LE_SERVICE_H
#define SI_LE_SERVICE_H

#include "system/timer.h"

void *le_alloc_checked(unsigned size);
void le_free(void *memory);
unsigned le_timer_start(unsigned ms, TimerCallback callback);
void le_timer_bind(unsigned timer, void *argument);
void le_timer_cancel(unsigned timer);

#endif
