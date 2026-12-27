#include "switch/rumble.h"
#include "reconstruction/ram.h"

#pragma code_seg(".text.switch.reports")

static inline void extend(Motor motor)
{
    Rumble *rumble = &controller.rumble;
    if (!rumble->timeout[motor])
        rumble->timeout[motor] = 20;
    else if (rumble->timeout[motor] <= 4 && !rumble->kick[motor])
        rumble->timeout[motor] += 5;
    rumble->request[motor] = 255;
}

void switch_rumble_apply(void)
{
    if (controller.rumble_override.active)
        return;
    RumblePacket *packet = &controller.switch_rumble;
    controller.rumble_level = 0;
    /* Decode both motors on the same transport. Store the left result
     * before decoding the right band. */
    uint8_t left, right;
    if (controller.switch_usb) {
        left = switch_rumble_usb(&packet->motor[MOTOR_LEFT]);
        controller.rumble_level = left;
        right = switch_rumble_usb(&packet->motor[MOTOR_RIGHT]);
    } else {
        left = switch_rumble_wireless(&packet->motor[MOTOR_LEFT]);
        controller.rumble_level = left;
        right = switch_rumble_wireless(&packet->motor[MOTOR_RIGHT]);
    }
    if (left) {
        extend(MOTOR_LEFT);
        controller.rumble_level = left = 255;
    }
    if (right) {
        extend(MOTOR_RIGHT);
        right = 255;
    }
    rumble_update(left, right);
}
