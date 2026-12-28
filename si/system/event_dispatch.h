#ifndef SI_EVENT_DISPATCH_H
#define SI_EVENT_DISPATCH_H

#include "base/list.h"
#include "kernel/semaphore.h"
#include "system/event_queue.h"
#include <stdbool.h>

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

extern EventDispatcher events;

_Static_assert(sizeof(EventDispatcher) == 36 && offsetof(EventDispatcher, selected_types) == 1 &&
                   offsetof(EventDispatcher, broadcast) == 2 &&
                   offsetof(EventDispatcher, owner) == 12 &&
                   offsetof(EventDispatcher, queue) == 16 &&
                   offsetof(EventDispatcher, handlers) == 28,
               "event dispatcher");

typedef struct {
    ListHead link;
    void *context;
    EventHandler callback;
    const char *task;
    uint8_t available, posting;
    uint8_t priority, mask;
    uint16_t id;
} Listener;

_Static_assert(sizeof(Listener) == 28 && offsetof(Listener, callback) == 12 &&
                   offsetof(Listener, id) == 24,
               "event listener");

void event_abort(void);
void append_listener(Listener *listener);
bool listener_matches_owner(const Listener *listener, const char *owner);

#endif
