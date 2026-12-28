#ifndef SI_BLUETOOTH_ACTIVITY_STATE_H
#define SI_BLUETOOTH_ACTIVITY_STATE_H

#include "base/list.h"
#include "bluetooth/activity.h"
#include <stdint.h>

typedef struct {
    uint32_t idle_until;
    uint8_t idle_active;
    RadioActivity idle;
} RadioSchedule;

extern RadioSchedule radio_schedule;

/* Every activity that takes turns on the Classic radio, and the slot timer
 * that ends the current turn. */
extern ListHead radio_activities;
extern uint8_t activity_timer;

#endif
