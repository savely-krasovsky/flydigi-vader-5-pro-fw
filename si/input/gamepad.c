#include "input/gamepad.h"
#include "driver/board_io.h"
#include "driver/buttons.h"
#include "input/sample.h"
#include "link/board.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"

static uint32_t button(uint32_t mask, Button source, PadButton target)
{
    return ((mask >> source) & 1u) << target;
}

static uint32_t gamepad_buttons(uint32_t mask)
{
    return button(mask, UP, PAD_UP) | button(mask, RIGHT, PAD_RIGHT) |
           button(mask, DOWN, PAD_DOWN) | button(mask, LEFT, PAD_LEFT) | button(mask, A, PAD_A) |
           button(mask, B, PAD_B) | button(mask, SELECT_BUTTON, PAD_SELECT) |
           button(mask, X, PAD_X) | button(mask, Y, PAD_Y) | button(mask, START, PAD_START) |
           button(mask, LB, PAD_LB) | button(mask, RB, PAD_RB) | button(mask, LT, PAD_LT) |
           button(mask, RT, PAD_RT) | button(mask, LS, PAD_LS) | button(mask, RS, PAD_RS) |
           button(mask, MENU, PAD_MENU) | button(mask, HOME, PAD_HOME);
}

void gamepad_sample(void)
{
    controller.lt = 0;
    controller.rt = 0;
    controller.buttons = gamepad_buttons(sample_buttons());
    controller.lt = sample_lt();
    controller.rt = sample_rt();
    if (!board_home_released()) {
        controller.buttons |= 1u << PAD_HOME;
        controller.flags |= 1;
    }
    if (board_wake_held()) {
        board.display_enabled = 1;
        controller.wake_delay = 80;
        controller.pending_mode = WAKE_MODE;
        task_post(bt_main_name, BT_POWER_OFF, 0, NULL);
    }
}
