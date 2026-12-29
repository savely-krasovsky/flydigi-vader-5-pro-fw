#ifndef SI_MODE_H
#define SI_MODE_H

#include "apps/gamepad/link/wire.h"
#include "apps/gamepad/settings/settings.h"

/* Provided by apps/gamepad/, which owns the tasks that change the mode. */
void mode_reset(void);
void mode_select(Group group, Action action);
void mode_pair(void);
void select_wireless(Group group, PendingMode pending);

#endif
