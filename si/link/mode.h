#ifndef SI_MODE_H
#define SI_MODE_H

#include "base/wire.h"
#include "storage/records.h"

typedef enum { UPDATE_BLUETOOTH = 0x5a05, UPDATE_LE_TEST = 0x5a09 } UpdateMode;

void mode_reset(void);
void mode_select(Group group, Action action);
void select_wireless(Group group, PendingMode pending);
void mode_update(UpdateMode mode);

#endif
