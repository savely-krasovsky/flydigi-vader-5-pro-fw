#ifndef SI_EVENT_REGISTRY_H
#define SI_EVENT_REGISTRY_H

#include "system/event_dispatch.h"

enum { NO_MEMORY = -12 };

void event_abort(void);
void append_listener(Listener *listener);
int event_start(void);
int event_queue_create(void);

#endif
