#ifndef SI_FEEDBACK_RUMBLE_STATE_H
#define SI_FEEDBACK_RUMBLE_STATE_H

#include "apps/gamepad/feedback/rumble.h"

typedef struct {
    Rumble rumble;
    uint8_t motors[MOTOR_COUNT];
    MotorLatch latch[MOTOR_COUNT];
    MotorLatch override;
} RumbleState;

extern RumbleState rumble_state;

#endif
