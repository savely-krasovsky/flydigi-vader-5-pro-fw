#include "base/state.h"
#include "switch/rumble.h"
#include "switch/session_state.h"

MODULE_STATE uint8_t switch_level;

void switch_rumble_apply(void)
{
    if (rumble_overridden())
        return;
    RumblePacket *packet = &switch_session.rumble;
    switch_level = 0;
    /* Decode both motors on the same transport. Store the left result
     * before decoding the right band. */
    uint8_t left, right;
    if (switch_session.usb) {
        left = switch_rumble_usb(&packet->motor[MOTOR_LEFT]);
        switch_level = left;
        right = switch_rumble_usb(&packet->motor[MOTOR_RIGHT]);
    } else {
        left = switch_rumble_wireless(&packet->motor[MOTOR_LEFT]);
        switch_level = left;
        right = switch_rumble_wireless(&packet->motor[MOTOR_RIGHT]);
    }
    if (left) {
        rumble_extend(MOTOR_LEFT);
        switch_level = left = 255;
    }
    if (right) {
        rumble_extend(MOTOR_RIGHT);
        right = 255;
    }
    rumble_update(left, right);
}
