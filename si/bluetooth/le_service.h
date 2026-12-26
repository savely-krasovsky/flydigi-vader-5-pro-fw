#ifndef SI_LE_SERVICE_H
#define SI_LE_SERVICE_H

#include "system/timer.h"
#include "base/list.h"

void *le_allocate(unsigned size);
void le_release(void *data);
void *le_alloc_checked(unsigned size);
void le_free(void *memory);
void le_add_tail(ListHead *entry, ListHead *head);
void le_count_sent(volatile unsigned *count);
void le_consume_sent(volatile unsigned *count);
unsigned le_timer_start(unsigned ms, TimerCallback callback);
void le_timer_bind(unsigned timer, void *argument);
void le_timer_cancel(unsigned timer);

#endif
