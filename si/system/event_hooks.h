#ifndef SI_EVENT_HOOKS_H
#define SI_EVENT_HOOKS_H

#include "system/event.h"

typedef struct {
    unsigned types;
    void (*callback)(SystemEvent *);
} EventHook;

_Static_assert(sizeof(EventHook) == 8, "static event handler");

enum { EVENT_HOOKS = 1 };
extern const EventHook event_hooks[EVENT_HOOKS];

#endif
