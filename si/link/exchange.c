#include "link/exchange.h"
#include "driver/buttons.h"
#include "reconstruction/startup.h"
#include "reconstruction/ram.h"
#include "system/arithmetic.h"
#include <stdbool.h>
#include <string.h>

enum { PAIR_CABLE = 0x10, PAIR_WIRELESS = 0x30, LINK_NONE = 0, LINK_POWER = 1, LINK_HOST = 2 };

#pragma code_seg(".text.buttons_trigger")
FrameResult exchange_report(void)
{
    /* The SPI interrupt samples connection state shared with the USB and Bluetooth tasks. */
    const volatile Controller *pad = &controller;
    ButtonSample keys = buttons_read();
    bool powered = pad->input_power;
    bool configured = !pi32_low_bit_clear(controller.link_state);
    bool report_host = !powered || configured;
    uint8_t link = report_host ? (pad->flags & USB_HOST ? LINK_HOST : LINK_NONE) : LINK_POWER;

    board_update_pairing();
    /* Bluetooth and Flashplay publish motor levels outside the SPI handler.
     * Sample right before left, prior to initializing the reply. */
    const volatile Board *motors = &board;
    uint8_t right = motors->right, left = motors->left;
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
#pragma code_seg()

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
