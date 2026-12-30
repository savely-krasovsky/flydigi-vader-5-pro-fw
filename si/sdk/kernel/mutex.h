#ifndef SI_MUTEX_H
#define SI_MUTEX_H

#include "kernel/queue.h"

typedef StaticSemaphore_t Mutex;

int os_mutex_create(Mutex *mutex);
int os_mutex_pend(Mutex *mutex, int timeout);
int os_mutex_post(Mutex *mutex);

#endif
