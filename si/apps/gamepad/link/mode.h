#ifndef SI_MODE_H
#define SI_MODE_H

#include "link/wire.h"
#include "settings/settings.h"

/* The gamepad tasks handle mode changes. */
void mode_reset(void);
void mode_select(Group group, Action action);
void mode_pair(void);
void select_wireless(Group group, PendingMode pending);

#endif
