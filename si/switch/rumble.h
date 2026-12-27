#ifndef SI_SWITCH_RUMBLE_H
#define SI_SWITCH_RUMBLE_H

#include "feedback/rumble.h"
#include <stdbool.h>

/* Wireless output frames arrive after removal of the H4 packet type. */
enum { SWITCH_ACL_PREFIX = 9 };

typedef struct {
    uint8_t high_frequency, high_amplitude, low_frequency, low_amplitude;
} RumbleBand;

typedef struct {
    uint8_t report, sequence;
    RumbleBand motor[MOTOR_COUNT];
} RumblePacket;

_Static_assert(sizeof(RumbleBand) == 4 && sizeof(RumblePacket) == 10 &&
                   offsetof(RumblePacket, motor) == 2,
               "Switch rumble");

bool switch_rumble_usb(RumbleBand *band);
uint8_t switch_rumble_wireless(RumbleBand *band);
void switch_rumble_apply(void);
void switch_rumble_receive(const uint8_t *data);

#endif
