#ifndef SI_BLUETOOTH_ACTIVITY_STATE_H
#define SI_BLUETOOTH_ACTIVITY_STATE_H

#include "base/list.h"
#include "sdk/btctrler/activity.h"
#include <stdint.h>

/* Every activity that takes turns on the Classic radio, and the slot timer
 * that ends the current turn. */
extern ListHead radio_activities;
extern uint8_t activity_timer;

#endif
