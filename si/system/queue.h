#ifndef SI_QUEUE_H
#define SI_QUEUE_H

#include "system/list.h"
#include <stdbool.h>

typedef enum { QUEUE_DATA, QUEUE_MUTEX, QUEUE_COUNTING, QUEUE_TASK = 5 } QueueType;
typedef enum { WAIT_OK, WAIT_IN_INTERRUPT = 3, WAIT_TIMEOUT = 11 } WaitResult;
enum { QUEUE_UNLOCKED = -1, QUEUE_RECEIVED = 1 };

typedef struct Queue {
    uint8_t *head;
    union {
        uint8_t *end;
        Task *holder;
    };
    uint8_t *write;
    union {
        uint8_t *last_read;
        unsigned recursion;
    };
    TaskList senders, receivers;
    volatile unsigned count;
    unsigned capacity, item_size;
    volatile int8_t read_lock, write_lock;
    uint8_t is_static;
    unsigned trace_id;
    uint8_t type;
} Queue;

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
/* This RTOS service returns a full word, with one denoting a successful read. */
int queue_receive(Queue *queue, void *item, uint32_t ticks, bool peek);
void queue_send_irq(Queue *queue, const void *item, unsigned *preempt);
void queue_receive_irq(Queue *queue, void *item);
void queue_unlock(Queue *queue);
bool queue_empty(const Queue *queue);

/* Internal ring update shared with the interrupt-side sender.
 * Requires masked interrupts and room for one item. */
bool enqueue(Queue *queue, const void *item);

#endif
