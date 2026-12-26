#ifndef SI_EVENT_DISPATCH_H
#define SI_EVENT_DISPATCH_H

#include "base/list.h"
#include "system/event_queue.h"
#include "system/semaphore.h"

typedef struct {
    uint8_t initialized, selected_types, broadcast, filter_keys;
    uint8_t key_busy, suppressed_key;
    int timeout_ms;
    const char *owner;
    EventQueue *queue;
    Semaphore *ready;
    unsigned sequence;
    ListHead handlers;
} EventDispatcher;

_Static_assert(sizeof(EventDispatcher) == 36 && offsetof(EventDispatcher, queue) == 16 &&
                   offsetof(EventDispatcher, handlers) == 28,
               "event dispatcher");

#endif
