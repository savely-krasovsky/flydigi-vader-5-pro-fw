#include "link/exchange.h"
#include "driver/buttons.h"
#include "link/board.h"
#include "reconstruction/ram.h"
#include <string.h>

enum {
    PAIR_SEARCHING = 0,
    PAIR_LINKED = 1,
    PAIR_CABLE = 0x10,
    PAIR_WIRELESS = 0x30,
    LINK_NONE = 0,
    LINK_POWER = 1,
    LINK_HOST = 2
};

static void update_pairing(void)
{
    /* Preserve a pending reset code while the link is down. */
    if (controller.flags & PEER_LINKED)
        board.pairing = PAIR_LINKED;
    else if (board.pairing == PAIR_LINKED)
        board.pairing = PAIR_SEARCHING;
}

FrameResult exchange_report(void)
{
    uint32_t buttons = buttons_read();
    uint8_t power = buttons_power();
    uint8_t link = controller.input_power && !(controller.link_state & 1)
                       ? LINK_POWER
                       : (controller.flags & USB_HOST ? LINK_HOST : LINK_NONE);

    update_pairing();
    uint8_t left = board.left, right = board.right;
    Frame reply;
    frame_init(&reply, EXCHANGE);
    BoardReport *report = &reply.report;
    uint8_t kind = controller.flags & USB_HOST ? PAIR_CABLE : PAIR_WIRELESS;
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
    update_pairing();
    if (controller.mode == MODE_SWITCH) {
        board.left = controller.motors[MOTOR_LEFT];
        board.right = controller.motors[MOTOR_RIGHT];
    }
    memcpy(&controller.sample, frame->sample, sizeof controller.sample);
    exchange_report();
}
