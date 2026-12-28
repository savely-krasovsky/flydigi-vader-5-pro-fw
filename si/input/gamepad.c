#include "input/gamepad.h"
#include "base/state.h"
#include "driver/buttons.h"
#include "feedback/rumble.h"
#include "input/pad_input.h"
#include "input/sample.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "link/board.h"
#include "link/exchange.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include <stdint.h>

PadInput pad_input;

uint32_t sample_buttons(void)
{
    /* The mask starts at an odd byte in the SPI payload. */
    const volatile uint8_t *buttons = main_sample()->buttons;
    return buttons[0] | ((uint32_t)buttons[1] << 8) | ((uint32_t)buttons[2] << 16) |
           ((uint32_t)buttons[3] << 24);
}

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
        link_flags_set(1);
    }
    if (board_wake_held()) {
        board_set_display(true);
        connection_set_wake_delay(80);
        mode_state_set_pending(WAKE_MODE);
        task_post(bt_main_name, BT_POWER_OFF, 0, NULL);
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
