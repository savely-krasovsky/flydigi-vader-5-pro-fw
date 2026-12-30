#ifndef SI_EVENT_HOOKS_H
#define SI_EVENT_HOOKS_H

#include "system/event.h"

typedef struct {
    unsigned types;
    void (*callback)(SystemEvent *);
} EventHook;

_Static_assert(sizeof(EventHook) == 8, "static event handler");

#define SYS_EVENT_HANDLER(type, fn, priority)                                                      \
    static const EventHook event_handler_##fn                                                      \
        __attribute__((section(".sys_event." #priority ".handler"), used)) = {type, fn}

extern const EventHook sys_event_handler_begin[], sys_event_handler_end[];

#endif
