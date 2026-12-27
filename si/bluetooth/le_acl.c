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

/* Both serial writes and Flashplay commands publish the payload in
 * wire order. The shared receive flag goes up after the final byte. */
static inline void receive_value(const uint8_t *value, int length)
{
    for (uint16_t i = 0; i < length; i++)
        controller.le_write.bytes[i] = value[i];
    controller.le_received = 1;
}

static void write_request(uint16_t handle, const uint8_t *value, int length)
{
    if (controller.flashplay.pair == LE_SERIAL_PROFILE) {
        receive_value(value, length);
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

static void write_command(const uint8_t *value, int length)
{
    receive_value(value, length);
    controller.le_subscribed = 1;
    controller.peer_state = 1;
    flashplay_command(controller.le_write.bytes, length);
}

void le_acl(const uint8_t *packet, uint8_t handle_low)
{
    /* The two channel bytes are reused in the request record. The low
     * handle byte is the one the host already used to choose this path. */
    uint8_t *channel = (uint8_t *)&controller.att_channel;
    uint8_t low = packet[6];
    channel[0] = low;
    uint8_t high = packet[7];
    channel[1] = high;
    uint8_t *handle = (uint8_t *)&controller.le_handle.value;
    handle[0] = handle_low;
    handle[1] = packet[1];
    controller.le_handle.value &= 0xfff;

    /* The first two payload bytes are latched before publishing the CID.
     * A request with no handle range still updates these shared fields. */
    LeRequest *request = &controller.le_request;
    uint8_t first = packet[9], second = packet[10];
    uint8_t *cid = (uint8_t *)&request->channel;
    cid[0] = low;
    cid[1] = high;
    uint8_t *start = (uint8_t *)&request->start;
    start[0] = first;
    start[1] = second;
    bt_copy16(&request->end, packet + 11);
    uint16_t handle_id = first | second << 8;
    switch (request->channel) {
        case SMP_CID:
            smp_receive(packet + 8);
            break;
        case LE_SIGNALING:
            if (packet[8] == UPDATE_REQUEST)
                parameter_update(packet[9]);
            break;
        default:
            if (packet[8] == ATT_READ)
                att_read(handle_id);
            else if (packet[8] == ATT_READ_BLOB)
                att_read_blob(handle_id);
            else if (packet[8] == ATT_WRITE)
                write_request(handle_id, packet + 11, packet[4] - 3);
            else if (packet[8] == ATT_WRITE_COMMAND)
                write_command(packet + 11, packet[4] - 3);
            else
                att_discover(packet + 8);
            break;
    }
}
