#include "usb/hid.h"
#include "switch/report.h"
#include "reconstruction/ram.h"

#pragma code_seg(".text.switch.reports")

static const uint8_t address_reply[USB_PACKET_SIZE] = {
    0x81, HANDSHAKE_ADDRESS, 0, 3, 0x92, 0x5b, 0, 0xff, 0xff, 0xff};

void hid_send_address(void)
{
    controller.motors[MOTOR_LEFT] = 0;
    controller.motors[MOTOR_RIGHT] = 0;
    controller.usb_phase = 2;
    uint8_t *reply = controller.report_work.bytes;
    for (unsigned i = 0; i < sizeof address_reply; i++)
        reply[i] = address_reply[i];
    for (unsigned i = 0; i < sizeof controller.local_address; i++)
        reply[4 + i] = controller.local_address[i];
    controller.switch_mode = SWITCH_STANDARD;
    usb_send_report(reply, USB_PACKET_SIZE);
}
