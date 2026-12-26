#ifndef SI_MUTEX_H
#define SI_MUTEX_H

#include "system/queue.h"

typedef Queue Mutex;

void mutex_create(Mutex *mutex);
WaitResult mutex_lock(Mutex *mutex, unsigned ticks);
void mutex_unlock(Mutex *mutex);

#endif
