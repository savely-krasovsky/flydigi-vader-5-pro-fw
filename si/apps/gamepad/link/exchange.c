#include "apps/gamepad/link/exchange.h"
#include "apps/gamepad/include/buttons.h"
#include "driver/charger_detect.h"
#include "apps/gamepad/feedback/rumble.h"
#include "apps/gamepad/link/board.h"
#include "apps/gamepad/link/board_state.h"
#include "apps/gamepad/link/bus_state.h"
#include "apps/gamepad/state/cable.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"
#include <stdbool.h>
#include <string.h>

enum { PAIR_CABLE = 0x10, PAIR_WIRELESS = 0x30, LINK_NONE = 0, LINK_POWER = 1, LINK_HOST = 2 };
enum { PAIRING_MASK = 15 };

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
     * Sample right before left, prior to initializing the reply. */
    const volatile Board *motors = &board;
    uint8_t right = motors->right, left = motors->left;
    Frame reply;
    frame_init(&reply, EXCHANGE);
    BoardReport *report = &reply.report;
    uint8_t kind = link_flags_test(USB_HOST) ? PAIR_CABLE : PAIR_WIRELESS;
    report->pairing = kind | (board.pairing & PAIRING_MASK);
    /* Main takes a little-endian mask at an odd offset. */
    report->buttons[0] = (uint8_t)keys.mask;
    report->buttons[1] = (uint8_t)(keys.mask >> 8);
    report->buttons[2] = (uint8_t)(keys.mask >> 16);
    report->buttons[3] = (uint8_t)(keys.mask >> 24);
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
    if (mode_state()->mode == MODE_SWITCH) {
        board.left = rumble_motor(MOTOR_LEFT);
        board.right = rumble_motor(MOTOR_RIGHT);
    }
    memcpy(&bus_state.sample, sample, sizeof bus_state.sample);
    exchange_report();
}

const volatile MainSample *main_sample(void)
{
    return &bus_state.sample;
}
