#ifndef SI_EVENT_DISPATCH_H
#define SI_EVENT_DISPATCH_H

#include "base/list.h"
#include "kernel/semaphore.h"
#include "system/event.h"
#include "system/generic/circular_buf.h"
#include <stdbool.h>

_Static_assert(sizeof(cbuffer_t) == 36 && offsetof(cbuffer_t, begin) == 0 &&
                   offsetof(cbuffer_t, end) == 4 && offsetof(cbuffer_t, read_ptr) == 8 &&
                   offsetof(cbuffer_t, write_ptr) == 12 && offsetof(cbuffer_t, tmp_ptr) == 16 &&
                   offsetof(cbuffer_t, tmp_len) == 20 && offsetof(cbuffer_t, data_len) == 24 &&
                   offsetof(cbuffer_t, total_len) == 28 && offsetof(cbuffer_t, lock) == 32,
               "BR23 event ring");

typedef struct {
    uint8_t initialized, selected_types, broadcast, filter_keys;
    uint8_t key_busy, suppressed_key;
    int timeout_ms;
    const char *owner;
    cbuffer_t *queue;
    Semaphore *ready;
    unsigned sequence;
    ListHead handlers;
} EventDispatcher;

/* EventDispatcher.suppressed_key */
enum { NO_KEY = 255 };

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

#endif
