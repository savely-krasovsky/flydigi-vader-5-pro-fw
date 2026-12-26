#ifndef SI_LE_WATCHDOG_H
#define SI_LE_WATCHDOG_H

#include "bluetooth/le_link.h"

void le_supervision_expired(void *context);
void le_cancel_supervision(LeLink *link);
void le_cancel_response(LeLink *link);

#endif
