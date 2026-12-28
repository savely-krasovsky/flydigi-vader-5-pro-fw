#include "base/state.h"
#include "feedback/rumble.h"
#include "input/gamepad.h"
#include "input/pad_input.h"
#include "system/connection.h"
#include "system/flags.h"
#include <stdint.h>

MODULE_STATE struct {
    uint8_t latch;
    uint8_t changed;
} level_gesture;

enum { PROFILE_BUTTON = 1u << 19 };

static inline void set_profile(uint8_t level)
{
    rumble_set_profile(level);
    level_gesture.changed = 1;
    rumble_override(level);
}

/* The shared gamepad loop includes a local profile gesture. The normal
 * Main button translation on this board never sets PROFILE_BUTTON. */
static void profile_gesture(void)
{
    if (!(pad_input.buttons & PROFILE_BUTTON)) {
        level_gesture.latch = 0;
        if (level_gesture.changed)
            level_gesture.changed = 0;
        return;
    }
    unsigned y = pad_input.stick_bytes[1];
    if (level_gesture.latch != 0) {
        if (y >= 113 && y <= 143)
            level_gesture.latch = 0;
        return;
    }
    /* The serial task may replace the profile. A gesture at either stop
     * still writes the boundary level, even when it does not change. */
    if (y < 64) {
        level_gesture.latch = 1;
        switch (rumble_profile()) {
            case 0:
                rumble_set_profile(0);
                return;
            case RUMBLE_LOW:
                set_profile(0);
                break;
            case RUMBLE_MEDIUM:
                set_profile(RUMBLE_LOW);
                break;
            case RUMBLE_DEFAULT:
                set_profile(RUMBLE_MEDIUM);
                break;
            default:
                set_profile(RUMBLE_DEFAULT);
        }
    } else if (y > 192) {
        level_gesture.latch = 1;
        uint8_t previous = rumble_profile();
        switch (previous) {
            case 0:
                set_profile(RUMBLE_LOW);
                break;
            case RUMBLE_LOW:
                set_profile(RUMBLE_MEDIUM);
                break;
            case RUMBLE_MEDIUM:
                set_profile(RUMBLE_DEFAULT);
                break;
            default:
                rumble_set_profile(RUMBLE_DEFAULT);
                if (previous != RUMBLE_DEFAULT)
                    level_gesture.changed = 1;
                rumble_override(RUMBLE_DEFAULT);
        }
    }
}

void gamepad_feedback(void)
{
    if (connection_state()->hid_ready != 0 || link_flags_test(USB_HOST)) {
        profile_gesture();
        rumble_tick();
    } else {
        rumble_set_motor(MOTOR_LEFT, 0);
        rumble_set_motor(MOTOR_RIGHT, 0);
    }
}
