#ifndef SI_MODE_H
#define SI_MODE_H

#include "base/wire.h"
#include "system/settings.h"

typedef enum { UPDATE_BLUETOOTH = 0x5a05, UPDATE_LE_TEST = 0x5a09 } UpdateMode;

/* Provided by apps/gamepad/, which owns the tasks that change the mode. */
void mode_reset(void);
void mode_select(Group group, Action action);
void mode_pair(void);
void select_wireless(Group group, PendingMode pending);

void mode_update(UpdateMode mode);

#endif
