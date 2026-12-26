#ifndef SI_SEMAPHORE_H
#define SI_SEMAPHORE_H

#include "system/queue.h"

typedef Queue Semaphore;
typedef enum { WAIT_OK, WAIT_IN_INTERRUPT = 3, WAIT_TIMEOUT = 11 } WaitResult;

void semaphore_create(Semaphore *sem, unsigned count);
WaitResult semaphore_wait(Semaphore *sem, unsigned ticks);
void semaphore_post(Semaphore *sem);

#endif
