#include "feedback/rumble.h"
#include "input/reports.h"
#include "switch/report.h"
#include "switch/session_state.h"
#include "system/cable.h"
#include "system/peers.h"
#include "usb/hid.h"

static const uint8_t address_reply[USB_PACKET_SIZE] = {
    0x81, HANDSHAKE_ADDRESS, 0, 3, 0x92, 0x5b, 0, 0xff, 0xff, 0xff};

void hid_send_address(void)
{
    rumble_set_motor(MOTOR_LEFT, 0);
    rumble_set_motor(MOTOR_RIGHT, 0);
    cable_set_phase(2);
    uint8_t *reply = gamepad_work_report()->bytes;
    for (unsigned i = 0; i < sizeof address_reply; i++)
        reply[i] = address_reply[i];
    for (unsigned i = 0; i < sizeof peers_state()->local_address; i++)
        reply[4 + i] = peers_state()->local_address[i];
    switch_session.report_id = SWITCH_STANDARD;
    usb_send_report(reply, USB_PACKET_SIZE);
}
