#ifndef SI_EVENT_HOOKS_H
#define SI_EVENT_HOOKS_H

#include "system/event.h"

typedef struct {
    unsigned types;
    void (*callback)(SystemEvent *);
} EventHook;

_Static_assert(sizeof(EventHook) == 8, "static event handler");

extern const EventHook event_hooks[], event_hooks_end[];

#endif
