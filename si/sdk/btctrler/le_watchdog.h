#ifndef SI_LE_WATCHDOG_H
#define SI_LE_WATCHDOG_H

#include "sdk/btctrler/le_callbacks.h"

void le_supervision_expired(void *context);
void le_cancel_supervision(LeLink *link);
void le_cancel_response(LeLink *link);
void le_at_event(LeLink *link, LeAction action, unsigned event);
void le_after_event(LeLink *link, LeAction action, unsigned event);

#endif
