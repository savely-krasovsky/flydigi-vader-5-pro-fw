#ifndef SI_SEMAPHORE_H
#define SI_SEMAPHORE_H

typedef struct Queue Semaphore;

void semaphore_create(Semaphore *sem, unsigned count);
int semaphore_wait(Semaphore *sem, unsigned ticks);
void semaphore_post(Semaphore *sem);

#endif
