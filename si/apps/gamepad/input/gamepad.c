#include "apps/gamepad/input/gamepad.h"
#include "base/state.h"
#include "apps/gamepad/include/buttons.h"
#include "apps/gamepad/feedback/rumble.h"
#include "apps/gamepad/input/pad_input.h"
#include "apps/gamepad/input/sample.h"
#include "apps/gamepad/link/board.h"
#include "apps/gamepad/include/bluetooth_events.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/settings/rumble_profile.h"
#include "apps/gamepad/usb/hid.h"
#include "system/os/os_api.h"
#include <stdint.h>

PadInput pad_input;

/* Ticks from the request to the power-off itself. */
enum { POWER_OFF_DELAY = 80 };

static uint32_t gamepad_buttons(uint32_t mask)
{
    uint32_t result = 0;
    if (mask & (1u << UP))
        result |= 1u << PAD_UP;
    if (mask & (1u << RIGHT))
        result |= 1u << PAD_RIGHT;
    if (mask & (1u << DOWN))
        result |= 1u << PAD_DOWN;
    if (mask & (1u << LEFT))
        result |= 1u << PAD_LEFT;
    if (mask & (1u << A))
        result |= 1u << PAD_A;
    if (mask & (1u << B))
        result |= 1u << PAD_B;
    if (mask & (1u << SELECT_BUTTON))
        result |= 1u << PAD_SELECT;
    if (mask & (1u << X))
        result |= 1u << PAD_X;
    if (mask & (1u << Y))
        result |= 1u << PAD_Y;
    if (mask & (1u << START))
        result |= 1u << PAD_START;
    if (mask & (1u << LB))
        result |= 1u << PAD_LB;
    if (mask & (1u << RB))
        result |= 1u << PAD_RB;
    if (mask & (1u << LT))
        result |= 1u << PAD_LT;
    if (mask & (1u << RT))
        result |= 1u << PAD_RT;
    if (mask & (1u << LS))
        result |= 1u << PAD_LS;
    if (mask & (1u << RS))
        result |= 1u << PAD_RS;
    if (mask & (1u << MENU))
        result |= 1u << PAD_MENU;
    if (mask & (1u << HOME))
        result |= 1u << PAD_HOME;
    return result;
}

void gamepad_sample(void)
{
    /* Publish each trigger separately in the shared state. Both clear
     * before the button snapshot, then LT and RT are sampled in order. */
    pad_input.lt = 0;
    pad_input.rt = 0;
    pad_input.buttons = gamepad_buttons(sample_buttons());
    pad_input.lt = sample_lt();
    pad_input.rt = sample_rt();
    if (!board_home_released()) {
        pad_input.buttons |= 1u << PAD_HOME;
        link_flags_set(USB_ADDRESS_SET);
    }
    if (board_wake_held()) {
        board_set_display(true);
        policy_set_wake_delay(POWER_OFF_DELAY);
        mode_state_set_pending(WAKE_MODE);
        os_taskq_post_type(bt_main_name, BT_POWER_OFF, 0, NULL);
    }
}

void gamepad_clear_buttons(void)
{
    pad_input.buttons = 0;
}

const PadInput *gamepad_state(void)
{
    return &pad_input;
}

void gamepad_set_hat(uint8_t value)
{
    pad_input.hat = value;
}

MODULE_STATE struct {
    uint8_t latch;
    uint8_t changed;
} level_gesture;

enum { PROFILE_BUTTON = 1u << 19 };

/* The upper byte of the left Y axis. The stick has to come back to the
 * middle between two gestures. */
enum { STICK_DOWN = 64, STICK_UP = 192, STICK_CENTER_LOW = 113, STICK_CENTER_HIGH = 143 };

static void set_profile(uint8_t level)
{
    rumble_set_profile(level);
    level_gesture.changed = 1;
    rumble_override(level);
}

/* The serial task may replace the profile. A gesture at either stop
 * still writes the boundary level, even when it does not change. */
static void lower_profile(void)
{
    switch (rumble_profile()) {
        case 0:
            rumble_set_profile(0);
            break;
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
            break;
    }
}

static void raise_profile(void)
{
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
            break;
    }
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
        if (y >= STICK_CENTER_LOW && y <= STICK_CENTER_HIGH)
            level_gesture.latch = 0;
        return;
    }
    if (y < STICK_DOWN) {
        level_gesture.latch = 1;
        lower_profile();
    } else if (y > STICK_UP) {
        level_gesture.latch = 1;
        raise_profile();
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
