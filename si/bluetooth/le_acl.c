#include "bluetooth/host.h"
#include "bluetooth/le_packet.h"
#include "reconstruction/startup.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/catalog.h"
#include "bluetooth/bytes.h"
#include "bluetooth/controller.h"
#include "bluetooth/serial.h"
#include "bluetooth/smp.h"
#include "profile/report.h"
#include "reconstruction/ram.h"

static void parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply)
{
    enum { SIGNAL_ID = 10 };
    startup.runtime.le_signal_id = identifier;
    const uint8_t *form = catalog.serial_literals.accept_parameters;
    unsigned size = sizeof catalog.serial_literals.accept_parameters;
    for (unsigned i = 0; i < size; i++)
        reply[i] = form[i];
    reply[H4_HANDLE] = handle;
    reply[H4_HANDLE + 1] = handle >> 8;
    reply[L2CAP_CHANNEL] = LE_SIGNALING;
    reply[L2CAP_CHANNEL + 1] = 0;
    reply[SIGNAL_ID] = identifier;
    controller_route_acl(reply + H4_HANDLE, size - H4_HANDLE);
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
        /* Answer before publishing readiness. The original handle selects
         * the state transition even if delivery changes the live request.
         * The firmware does not inspect the written configuration value. */
        switch (handle) {
            case HID_BATTERY_CCCD:
                att_write_complete();
                controller.control_state = 1;
                break;
            case HID_UART_CCCD:
                att_write_complete();
                controller.peer_state = 1;
                controller.interrupt_state = 1;
                break;
            default:
                att_write_complete();
                controller.peer_state = 1;
                break;
        }
    }
    att_update_parameters();
}

static void write_command(const uint8_t *value, int length, uint8_t *serial)
{
    receive_value(value, length);
    controller.le_subscribed = 1;
    controller.peer_state = 1;
    flashplay_command(controller.le_write.bytes, length, serial);
}

void le_acl(const uint8_t *packet, uint8_t handle_low, AclReplies *replies)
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
    uint16_t connection = controller.le_handle.value & 0xfff;
    controller.le_handle.value = connection;

    /* The host reads the type and first two payload bytes before
     * publishing the CID. Signaling reuses the first as its identifier.
     * Even requests without a handle range update the shared record. */
    LeRequest *request = &controller.le_request;
    uint16_t type = bt_load16(packet + 13);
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
            smp_receive(packet + 8, replies);
            break;
        case LE_SIGNALING:
            if (packet[8] == UPDATE_REQUEST)
                parameter_update(connection, first, replies->primary->standard);
            break;
        default: {
            uint8_t opcode = packet[8];
            AttBearer bearer = {{connection, connection >> 8}, {low, high}};
            if (opcode == ATT_WRITE)
                write_request(handle_id, packet + 11, packet[4] - 3);
            else if (opcode == ATT_WRITE_COMMAND)
                write_command(packet + 11, packet[4] - 3, replies->transfer->serial);
            else if (opcode == ATT_READ)
                att_read(handle_id, bearer, replies->primary);
            else if (opcode == ATT_READ_BLOB)
                att_read_blob(handle_id);
            else {
                AttQuery query = {packet + 8, bearer, handle_id, type, opcode};
                att_discover(&query, replies);
            }
            break;
        }
    }
}
