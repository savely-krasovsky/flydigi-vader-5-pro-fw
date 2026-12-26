#include "bluetooth/host.h"
#include "reconstruction/initial.h"
#include "bluetooth/att.h"
#include "bluetooth/bytes.h"
#include "bluetooth/controller.h"
#include "bluetooth/serial.h"
#include "bluetooth/smp.h"
#include "profile/report.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { LE_SIGNALING = 5, SECURITY = 6, UPDATE_REQUEST = 18, UPDATE_RESPONSE = 19 };

static void parameter_update(uint8_t identifier)
{
    runtime.le_signal_id = identifier;
    uint16_t handle = controller.le_handle;
    uint8_t reply[] = {handle, handle >> 8,     10,         0, 6, 0, LE_SIGNALING,
                       0,      UPDATE_RESPONSE, identifier, 2, 0, 0, 0};
    controller_route_acl(reply, sizeof reply);
}

static void write_request(unsigned handle, const uint8_t *value, unsigned length)
{
    if (controller.flashplay.pair == LE_SERIAL_PROFILE) {
        memcpy(controller.le_write.bytes, value, length);
        controller.le_received = 1;
        att_write_complete();
        controller.le_subscribed = 1;
        controller.peer_state = 1;
        controller.suspend_ticks = 0;
        serial_receive();
    } else if (controller.flashplay.pair == LE_HID_PROFILE) {
        att_write_complete();
        if (handle == 50) {
            controller.control_state = 1;
        } else {
            controller.peer_state = 1;
            if (handle == 41)
                controller.interrupt_state = 1;
        }
    }
    att_update_parameters();
}

static void write_command(const uint8_t *value, unsigned length)
{
    memcpy(controller.le_write.bytes, value, length);
    controller.le_received = 1;
    controller.le_subscribed = 1;
    controller.peer_state = 1;
    flashplay_command(controller.le_write.bytes, length);
}

void le_acl(uint8_t *packet, uint16_t length)
{
    (void)length;
    controller.att_channel = bt_read16(packet, 6);
    controller.le_handle = bt_read16(packet, 0) & 0xfff;
    controller.le_request.channel = controller.att_channel;
    controller.le_request.start = bt_read16(packet, 9);
    controller.le_request.end = bt_read16(packet, 11);
    switch (controller.le_request.channel) {
        case SECURITY:
            smp_receive(packet + 8);
            break;
        case LE_SIGNALING:
            if (packet[8] == UPDATE_REQUEST)
                parameter_update(packet[9]);
            break;
        default:
            if (packet[8] == ATT_READ)
                att_read(controller.le_request.start);
            else if (packet[8] == ATT_READ_BLOB)
                att_read_blob(controller.le_request.start, controller.le_request.end);
            else if (packet[8] == ATT_WRITE)
                write_request(controller.le_request.start, packet + 11, packet[4] - 3);
            else if (packet[8] == ATT_WRITE_COMMAND)
                write_command(packet + 11, packet[4] - 3);
            else
                att_discover(packet + 8);
            break;
    }
}
