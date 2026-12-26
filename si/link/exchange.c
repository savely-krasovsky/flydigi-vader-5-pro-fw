#include "link/exchange.h"
#include "driver/buttons.h"
#include "link/board.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { PAIR_CABLE = 0x10, PAIR_WIRELESS = 0x30, LINK_NONE = 0, LINK_POWER = 1, LINK_HOST = 2 };

static void sample(uint32_t *buttons, Button key)
{
    if (buttons_pressed(key))
        *buttons |= 1u << key;
}

/* Each key samples the live pin. Re-reading a port is intentional. */
static uint32_t read_buttons(void)
{
    uint32_t buttons = 0;
    sample(&buttons, UP);
    sample(&buttons, RIGHT);
    sample(&buttons, DOWN);
    sample(&buttons, LEFT);
    sample(&buttons, A);
    sample(&buttons, B);
    sample(&buttons, SELECT_BUTTON);
    sample(&buttons, X);
    sample(&buttons, Y);
    sample(&buttons, START);
    sample(&buttons, LB);
    sample(&buttons, RB);
    sample(&buttons, LT);
    sample(&buttons, RT);
    sample(&buttons, LS);
    sample(&buttons, RS);
    sample(&buttons, C);
    sample(&buttons, Z);
    sample(&buttons, M1);
    sample(&buttons, M2);
    sample(&buttons, M3);
    sample(&buttons, M4);
    sample(&buttons, M5);
    sample(&buttons, M6);
    sample(&buttons, MENU);
    sample(&buttons, MODE);
    return buttons;
}

FrameResult exchange_report(void)
{
    /* The SPI interrupt samples connection state shared with the USB and Bluetooth tasks. */
    const volatile Controller *pad = &controller;
    uint32_t buttons = read_buttons();
    uint8_t power = buttons_power();
    uint8_t link = pad->input_power && !(pad->link_state & 1)
                       ? LINK_POWER
                       : (pad->flags & USB_HOST ? LINK_HOST : LINK_NONE);

    board_update_pairing();
    uint8_t left = board.left, right = board.right;
    Frame reply;
    frame_init(&reply, EXCHANGE);
    BoardReport *report = &reply.report;
    uint8_t kind = pad->flags & USB_HOST ? PAIR_CABLE : PAIR_WIRELESS;
    report->pairing = kind | (board.pairing & 15);
    for (unsigned i = 0; i < sizeof report->buttons; i++)
        report->buttons[i] = buttons >> (8 * i);
    report->power = power;
    report->link = link;
    report->status = 0;
    report->left = left;
    report->right = right;
    return frame_send(&reply);
}

void exchange_receive(const Frame *frame)
{
    board_update_pairing();
    if (controller.mode == MODE_SWITCH) {
        board.left = controller.motors[MOTOR_LEFT];
        board.right = controller.motors[MOTOR_RIGHT];
    }
    memcpy(&controller.sample, frame->sample, sizeof controller.sample);
    exchange_report();
}
