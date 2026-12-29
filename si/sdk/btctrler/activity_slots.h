#ifndef SI_BLUETOOTH_ACTIVITY_SLOTS_H
#define SI_BLUETOOTH_ACTIVITY_SLOTS_H

#include "sdk/btctrler/activity.h"

/* Choose how many slots a turn of this activity takes next to those that are
 * already in the queue, and how many turns the link gets in a round. */
void activity_adjust(RadioActivity *activity);

#endif
