#include "link/exchange.h"
#include "driver/buttons.h"
#include "reconstruction/startup.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { PAIR_CABLE = 0x10, PAIR_WIRELESS = 0x30, LINK_NONE = 0, LINK_POWER = 1, LINK_HOST = 2 };

FrameResult exchange_report(void)
{
    /* The SPI interrupt samples connection state shared with the USB and Bluetooth tasks. */
    const volatile Controller *pad = &controller;
    ButtonSample keys = buttons_read();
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
    /* Main takes a little-endian mask at an odd offset. */
    report->buttons[0] = keys.mask;
    report->buttons[1] = keys.mask >> 8;
    report->buttons[2] = keys.mask >> 16;
    report->buttons[3] = keys.mask >> 24;
    report->power = keys.power;
    report->link = link;
    report->status = 0;
    report->left = left;
    report->right = right;
    return frame_send(&reply);
}

void exchange_receive(const uint8_t sample[sizeof(MainSample)])
{
    board_update_pairing();
    if (controller.mode == MODE_SWITCH) {
        startup.board.left = controller.motors[MOTOR_LEFT];
        startup.board.right = controller.motors[MOTOR_RIGHT];
    }
    memcpy(&controller.sample, sample, sizeof controller.sample);
    exchange_report();
}
