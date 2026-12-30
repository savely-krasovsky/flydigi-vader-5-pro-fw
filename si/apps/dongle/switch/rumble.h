#ifndef SI_SWITCH_RUMBLE_H
#define SI_SWITCH_RUMBLE_H

#include "feedback/rumble.h"
#include <stdbool.h>
#include <stddef.h>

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

typedef struct SwitchSession SwitchSession;

/* Whether a band runs its motor. The history is the last low amplitude of the
 * transport, which a later report on it can double. */
uint8_t switch_rumble_wireless(uint8_t *history, RumbleBand *band);
void switch_rumble_apply(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level);
void switch_rumble_receive(SwitchSession *session, uint8_t *wireless_level, uint8_t *usb_level,
                           const uint8_t *data);

#endif
