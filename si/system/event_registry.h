#ifndef SI_EVENT_REGISTRY_H
#define SI_EVENT_REGISTRY_H

#include "system/event_dispatch.h"
#include <stdbool.h>

void event_abort(void);
void append_listener(Listener *listener);
bool listener_matches_owner(const Listener *listener, const char *owner);

#endif
