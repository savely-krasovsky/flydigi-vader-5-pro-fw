#include "input/gamepad.h"
#include "driver/board_io.h"
#include "driver/buttons.h"
#include "input/sample.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"
#include "system/message.h"
#include "system/task_config.h"

uint32_t sample_buttons(void)
{
    /* The mask starts at an odd byte in the SPI payload. */
    const uint8_t *buttons = controller.sample.buttons;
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
    volatile Controller *pad = &controller;
    pad->lt = 0;
    pad->rt = 0;
    pad->buttons = gamepad_buttons(sample_buttons());
    pad->lt = sample_lt();
    pad->rt = sample_rt();
    if (!board_home_released()) {
        pad->buttons |= 1u << PAD_HOME;
        pad->flags |= 1;
    }
    if (board_wake_held()) {
        startup.board.display_enabled = 1;
        pad->wake_delay = 80;
        pad->pending_mode = WAKE_MODE;
        task_post(bt_main_name, BT_POWER_OFF, 0, NULL);
    }
}
