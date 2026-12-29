#ifndef SI_QUEUE_IRQ_H
#define SI_QUEUE_IRQ_H

#include "kernel/list.h"
#include "kernel/queue.h"
#include <stdbool.h>

void queue_send_irq(Queue *queue, const void *item, unsigned *preempt);

/* The caller holds the interrupt lock and has checked that there is room. */
bool enqueue(Queue *queue, const void *item);

bool scheduler_wake(TaskList *events);

#endif
