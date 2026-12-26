#ifndef SI_SEMAPHORE_H
#define SI_SEMAPHORE_H

#include "system/queue.h"

typedef Queue Semaphore;

void semaphore_create(Semaphore *sem, unsigned count);
WaitResult semaphore_wait(Semaphore *sem, unsigned ticks);
void semaphore_post(Semaphore *sem);

#endif
