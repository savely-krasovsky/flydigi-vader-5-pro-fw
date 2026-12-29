#ifndef SI_EVENT_QUEUE_H
#define SI_EVENT_QUEUE_H

#include "system/event.h"

enum { EVENT_BUFFER_SIZE = 256 };

typedef struct {
    uint8_t *begin, *end, *read, *write, *pending;
    unsigned reserved, used, capacity, lock;
} EventQueue;

_Static_assert(sizeof(EventQueue) == 36 && offsetof(EventQueue, used) == 24, "event ring");

extern SystemEvent current_event;
void event_queue_init(EventQueue *queue, uint8_t *buffer);
unsigned event_enqueue(EventQueue *queue, const SystemEvent *event);
unsigned event_dequeue(EventQueue *queue);

#endif
