#include "input/gamepad.h"
#include "driver/buttons.h"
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
        board.display_enabled = 1;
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
