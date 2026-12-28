#ifndef SI_QUEUE_IRQ_H
#define SI_QUEUE_IRQ_H

#include "kernel/list.h"
#include "kernel/queue.h"
#include <stdbool.h>

void queue_send_irq(Queue *queue, const void *item, unsigned *preempt);

/* Internal ring update shared with the interrupt-side sender.
 * Requires masked interrupts and room for one item. */
bool enqueue(Queue *queue, const void *item);

bool scheduler_wake(TaskList *events);

#endif
