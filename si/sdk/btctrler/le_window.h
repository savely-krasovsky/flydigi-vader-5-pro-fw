#ifndef SI_LE_WINDOW_H
#define SI_LE_WINDOW_H

#include "sdk/btctrler/le_link.h"

void le_defer_window(LeLink *link);
void le_apply_update(LeLink *link);

#endif
