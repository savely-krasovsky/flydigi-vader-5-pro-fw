#include "input/gamepad.h"
#include "reconstruction/ram.h"

enum { PROFILE_BUTTON = 1u << 19 };

static inline void set_profile(uint8_t level)
{
    volatile uint8_t *profile = &controller.rumble.profile;
    *profile = level;
    controller.gesture_changed = 1;
    rumble_override(level);
}

/* The shared gamepad loop includes a local profile gesture. The normal
 * Main button translation on this board never sets PROFILE_BUTTON. */
static void profile_gesture(void)
{
    if (!(controller.buttons & PROFILE_BUTTON)) {
        controller.gesture_latch = 0;
        if (controller.gesture_changed)
            controller.gesture_changed = 0;
        return;
    }
    unsigned y = controller.stick_bytes[1];
    if (__builtin_expect(controller.gesture_latch != 0, true)) {
        if (y >= 113 && y <= 143)
            controller.gesture_latch = 0;
        return;
    }
    /* The serial task may replace the profile. A gesture at either stop
     * still writes the boundary level, even when it does not change. */
    volatile uint8_t *profile = &controller.rumble.profile;
    if (y < 64) {
        controller.gesture_latch = 1;
        switch (__builtin_expect(*profile, 0)) {
            case 0:
                *profile = 0;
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
        controller.gesture_latch = 1;
        uint8_t previous = *profile;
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
                *profile = RUMBLE_DEFAULT;
                if (previous != RUMBLE_DEFAULT)
                    controller.gesture_changed = 1;
                rumble_override(RUMBLE_DEFAULT);
        }
    }
}

void gamepad_feedback(void)
{
    volatile uint32_t *flags = &controller.flags;
    if (__builtin_expect(controller.hid_ready != 0, false) || (*flags & USB_HOST)) {
        profile_gesture();
        rumble_tick();
    } else {
        controller.motors[MOTOR_LEFT] = 0;
        controller.motors[MOTOR_RIGHT] = 0;
    }
}
