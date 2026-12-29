#include "include_lib/btstack/gatt.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/serial.h"
#include "sdk/btstack/acl_reply.h"
#include "sdk/btstack/host_state.h"
#include "sdk/btstack/le_session.h"
#include "kernel/task.h"
#include "system/connection.h"

_Static_assert(ATT_VALUE + sizeof le_session.advertisement.text < ATT_READ_CAPACITY, "Full name");

void att_update_parameters(void)
{
    task_delay(1);
    le_request_parameters();
}

void att_reply_name(void)
{
    uint8_t length = le_session.advertisement.length - 1;
    const uint8_t *name = (const uint8_t *)le_session.advertisement.text;
    att_send_value(ATT_READ_REPLY, name, length, att_live_bearer());
}

bool att_server_enabled(void)
{
    return le_session.enabled != 0;
}

void att_subscribe(void)
{
    le_session.subscribed = 1;
    connection_set_peer(1);
}

void att_control_ready(void)
{
    host_state.control = 1;
}

/* A write publishes its flag only after the last byte. The length uses
 * the low byte of the L2CAP size less a header, so it can be negative. */
const SerialFrame *att_store_write(const uint8_t *value, int length)
{
    for (int i = 0; i < length; ++i)
        le_session.write.bytes[i] = value[i];
    le_session.received = 1;
    return &le_session.write;
}

const SerialFrame *att_take_write(void)
{
    if (!le_session.received)
        return NULL;
    le_session.received = 0;
    return &le_session.write;
}

void att_receive(const AttQuery *query, AclReplies *replies)
{
    AclPrimary *reply = replies->primary;
    uint16_t handle = bt_load16(query->start);
    const uint8_t *packet = query->packet;
    switch (query->opcode) {
        case ATT_WRITE:
            gatt_write_request(handle, packet + RX_ATT_WRITE_VALUE, att_write_length(packet));
            break;
        case ATT_WRITE_COMMAND:
            gatt_write_command(packet + RX_ATT_WRITE_VALUE, att_write_length(packet),
                               *reply->main + SHORT_REPLY);
            break;
        case ATT_READ:
            gatt_read(handle, query->bearer, *reply->main, reply->scratch->text);
            break;
        case ATT_READ_BLOB:
            gatt_read_blob(handle, &le_session.request);
            break;
        default:
            gatt_discover(query, &le_session.request, *reply->main);
            break;
    }
}
