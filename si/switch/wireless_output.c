#include "bluetooth/host.h"
#include "link/board.h"
#include "switch/request.h"
#include "switch/rumble.h"
#include "switch/session_state.h"
#include "switch/subcommand.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"

enum { HID_DATA_OUT = 0xa2 };

static void xbox_output(const uint8_t *packet, ClassicRequest request)
{
    if (request.identifier != 3 || (rumble_overridden() & 1))
        return;
    rumble_set_motor(MOTOR_LEFT, request.argument[1] * 255 / 100);
    rumble_set_motor(MOTOR_RIGHT, packet[14] * 255 / 100);
    uint8_t left = rumble_motor(MOTOR_LEFT);
    uint8_t right = rumble_motor(MOTOR_RIGHT);
    board_set_motors(left, right);
    rumble_update(left, right);
    if (packet[13])
        rumble_set_timeout(MOTOR_LEFT, 30);
    if (packet[14])
        rumble_set_timeout(MOTOR_RIGHT, 30);
}

void hid_output(const uint8_t *packet, ClassicRequest request)
{
    connection_set_wireless_ready(1);
    if (packet[8] != HID_DATA_OUT)
        return;
    if (mode_state()->mode == MODE_BLUETOOTH) {
        xbox_output(packet, request);
        return;
    }
    switch (request.identifier) {
        case 1:
            switch_session.subcommand = packet[19];
            switch_session.usb = 0;
            if (connection_state()->hid_ready)
                switch_subcommand(packet);
            break;
        case 0x10: {
            uint8_t *report = (uint8_t *)&switch_session.rumble;
            for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
                report[i] = packet[SWITCH_ACL_PREFIX + i];
            switch_rumble_apply();
            break;
        }
        case 0x11: {
            uint8_t size = packet[2] + 4;
            switch_session.mcu_length = size;
            for (unsigned i = 0; i < size; ++i)
                switch_session.mcu_mailbox[i] = packet[i];
            report_flags_set(MCU_PENDING);
            break;
        }
    }
}
