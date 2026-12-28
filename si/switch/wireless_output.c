#include "bluetooth/host.h"
#include "link/board.h"
#include "reconstruction/ram.h"
#include "switch/request.h"
#include "switch/rumble.h"
#include "switch/subcommand.h"

enum { HID_DATA_OUT = 0xa2 };

static void xbox_output(const uint8_t *packet, ClassicRequest request)
{
    if (request.identifier != 3 || (controller.rumble_override.active & 1))
        return;
    controller.motors[MOTOR_LEFT] = request.argument[1] * 255 / 100;
    controller.motors[MOTOR_RIGHT] = packet[14] * 255 / 100;
    board.left = controller.motors[MOTOR_LEFT];
    board.right = controller.motors[MOTOR_RIGHT];
    rumble_update(board.left, board.right);
    if (packet[13])
        controller.rumble.timeout[MOTOR_LEFT] = 30;
    if (packet[14])
        controller.rumble.timeout[MOTOR_RIGHT] = 30;
}

void hid_output(const uint8_t *packet, ClassicRequest request)
{
    controller.wireless_ready = 1;
    if (packet[8] != HID_DATA_OUT)
        return;
    if (controller.mode == MODE_BLUETOOTH) {
        xbox_output(packet, request);
        return;
    }
    switch (request.identifier) {
        case 1:
            controller.subcommand = packet[19];
            controller.switch_usb = 0;
            if (controller.hid_ready)
                switch_subcommand(packet);
            break;
        case 0x10: {
            uint8_t *report = (uint8_t *)&controller.switch_rumble;
            for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
                report[i] = packet[SWITCH_ACL_PREFIX + i];
            switch_rumble_apply();
            break;
        }
        case 0x11: {
            uint8_t size = packet[2] + 4;
            controller.mcu_length = size;
            for (unsigned i = 0; i < size; ++i)
                controller.mcu_mailbox[i] = packet[i];
            controller.report_flags |= MCU_PENDING;
            break;
        }
    }
}
