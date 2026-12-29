#ifndef SI_LE_META_H
#define SI_LE_META_H

#include "sdk/btctrler/le_event.h"

int le_meta_event(int subevent, const char *format, ...);
void le_update_complete(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_update_success(LeLink *link);

#endif
