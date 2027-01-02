#include "link/exchange.h"
#include "base/state.h"
#include "buttons.h"
#include "app_charge.h"
#include "feedback/rumble.h"
#include "link/board.h"
#include "state/cable.h"
#include "state/flags.h"
#include "state/mode_state.h"
#include <stdbool.h>
#include <string.h>

enum { PAIR_CABLE = 0x10, PAIR_WIRELESS = 0x30, LINK_NONE = 0, LINK_POWER = 1, LINK_HOST = 2 };
enum { PAIRING_MASK = 15 };

/* The last sample of Main. */
MODULE_STATE MainSample latest_sample;

void exchange_start(void)
{
    memset(&latest_sample, 0, sizeof latest_sample);
}

FrameResult exchange_report(void)
{
    /* The SPI interrupt samples connection state shared with the USB and Bluetooth tasks. */
    ButtonSample keys = buttons_read();
    bool powered = charger_input_present();
    bool configured = cable_state()->linked & 1;
    bool report_host = !powered || configured;
    uint8_t link = report_host ? (link_flags_test(USB_HOST) ? LINK_HOST : LINK_NONE) : LINK_POWER;

    board_update_pairing();
    /* Bluetooth and Flashplay publish motor levels outside the SPI handler.
     * Read them before initializing the reply. */
    BoardMotors motors = board_motors();
    Frame reply;
    frame_init(&reply, EXCHANGE);
    BoardReport *report = &reply.report;
    uint8_t kind = link_flags_test(USB_HOST) ? PAIR_CABLE : PAIR_WIRELESS;
    report->pairing = kind | (board_pairing() & PAIRING_MASK);
    /* Main takes a little-endian mask at an odd offset. */
    report->buttons[0] = (uint8_t)keys.mask;
    report->buttons[1] = (uint8_t)(keys.mask >> 8);
    report->buttons[2] = (uint8_t)(keys.mask >> 16);
    report->buttons[3] = (uint8_t)(keys.mask >> 24);
    report->power = keys.power;
    report->link = link;
    report->status = 0;
    report->left = motors.left;
    report->right = motors.right;
    return frame_send(&reply, sizeof reply.report);
}

void exchange_receive(const uint8_t sample[sizeof(MainSample)])
{
    board_update_pairing();
    if (mode_state()->mode == MODE_SWITCH) {
        uint8_t left = rumble_motor(MOTOR_LEFT);
        board_latch_motors(left, rumble_motor(MOTOR_RIGHT));
    }
    memcpy(&latest_sample, sample, sizeof latest_sample);
    exchange_report();
}

const volatile MainSample *main_sample(void)
{
    return &latest_sample;
}
