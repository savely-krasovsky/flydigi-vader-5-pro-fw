#include "bluetooth/host.h"
#include "bluetooth/le_packet.h"
#include "reconstruction/initial.h"
#include "bluetooth/att.h"
#include "bluetooth/bytes.h"
#include "bluetooth/controller.h"
#include "bluetooth/serial.h"
#include "bluetooth/smp.h"
#include "profile/report.h"
#include "reconstruction/ram.h"
#include <string.h>

const SerialLiterals serial_literals = {
    .product = {{0x14, 0x1a, 0x03, 0x19}, "18F500-P-A"},
    .accept_parameters = {LE_PACKET(LE_SIGNALING, 6), UPDATE_RESPONSE, 1, WORD(2), WORD(0)}};

static void parameter_update(uint8_t identifier)
{
    enum { HANDLE = 1, SIGNAL_ID = 10 };
    runtime.le_signal_id = identifier;
    uint8_t reply[sizeof serial_literals.accept_parameters];
    memcpy(reply, serial_literals.accept_parameters, sizeof reply);
    reply[HANDLE] = controller.le_handle.value;
    reply[HANDLE + 1] = controller.le_handle.value >> 8;
    reply[SIGNAL_ID] = identifier;
    controller_route_acl(reply + HANDLE, sizeof reply - HANDLE);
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
    controller.le_handle.value = bt_read16(packet, 0) & 0xfff;
    controller.le_request.channel = controller.att_channel;
    controller.le_request.start = bt_read16(packet, 9);
    controller.le_request.end = bt_read16(packet, 11);
    switch (controller.le_request.channel) {
        case SMP_CID:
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
