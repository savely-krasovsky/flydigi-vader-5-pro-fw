#include "system/event_hooks.h"

/* This board installs one static handler. It leaves key events available
 * to the listeners registered by tasks. */
static void key_event(SystemEvent *event)
{
    (void)event;
}

const EventHook event_hooks[EVENT_HOOKS] = {{EVENT_KEY, key_event}};
