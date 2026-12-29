#ifndef SI_QUEUE_H
#define SI_QUEUE_H

#include "kernel/list.h"
#include <stdbool.h>

typedef enum { QUEUE_DATA, QUEUE_MUTEX, QUEUE_COUNTING, QUEUE_TASK = 5 } QueueType;
enum { QUEUE_UNLOCKED = -1, QUEUE_RECEIVED = 1 };

enum { QUEUE_CONTROL_BYTES = 80 };

_Static_assert(sizeof(Queue) == QUEUE_CONTROL_BYTES && offsetof(Queue, senders) == 16 &&
                   offsetof(Queue, receivers) == 36,
               "queue lists");
_Static_assert(offsetof(Queue, count) == 56 && offsetof(Queue, item_size) == 64, "queue storage");
_Static_assert(offsetof(Queue, read_lock) == 68 && offsetof(Queue, is_static) == 70 &&
                   offsetof(Queue, type) == 76,
               "queue metadata");

Queue *queue_init(unsigned capacity, unsigned item_size, uint8_t *storage, Queue *queue,
                  QueueType type);

void queue_destroy(Queue *queue);
unsigned queue_count(const Queue *queue);
bool queue_send(Queue *queue, const void *item);
/* Returns QUEUE_RECEIVED or zero. */
int queue_receive(Queue *queue, void *item, uint32_t ticks, bool peek);
void queue_receive_irq(Queue *queue, void *item);
void queue_unlock(Queue *queue);
bool queue_empty(const Queue *queue);

#endif
