#ifndef SI_DRIVER_STANDBY_STATE_H
#define SI_DRIVER_STANDBY_STATE_H

#include "cpu/br23/sfc.h"

typedef struct {
    FlashPins flash_pins;
    uint8_t vd13_level;
} StandbyState;

extern StandbyState standby_state;

#endif
