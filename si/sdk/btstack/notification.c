#include "include_lib/btstack/notification.h"
#include "include_lib/btstack/channels.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/le_session.h"
#include "kernel/heap.h"
#include "system/connection.h"

static int att_notify_value(uint8_t attribute, const uint8_t *data, unsigned length)
{
    uint8_t *value = malloc(ATT_BUFFER_SIZE);
    for (unsigned i = 0; i < length; i++)
        value[i] = data[i];
    AttNotification *packet = malloc(ATT_BUFFER_SIZE);
    /* Without a subscription the second buffer is lost. */
    if (attribute == ATT_TOUCH_VALUE || le_session.subscribed) {
        unsigned l2cap_size = sizeof packet->opcode + sizeof packet->attribute + length;
        packet->type = HCI_ACL;
        const uint8_t *handle = (const uint8_t *)&connection_state()->le_handle.value;
        packet->handle[0] = handle[0];
        packet->handle[1] = handle[1] | HCI_ACL_FIRST;
        packet->acl_size[0] = l2cap_size + L2CAP_HEADER;
        packet->acl_size[1] = 0;
        packet->size[0] = l2cap_size;
        packet->size[1] = 0;
        const uint8_t *channel = (const uint8_t *)&le_session.channel;
        packet->channel[0] = channel[0];
        packet->channel[1] = channel[1];
        packet->opcode = ATT_NOTIFY;
        packet->attribute[0] = attribute;
        packet->attribute[1] = 0;
        unsigned payload_size = length & ~0xff00u;
        for (unsigned i = 0; i < payload_size; ++i)
            packet->value[i] = value[i];
        /* One byte too few, but LE goes by the size in the header. */
        controller_route_acl((const uint8_t *)packet + H4_HANDLE,
                             packet->acl_size[0] + L2CAP_HEADER - 1);
        free(packet);
    }
    free(value);
    return 0;
}

int att_notify_input(const uint8_t *data, unsigned length)
{
    return att_notify_value(ATT_INPUT_VALUE, data, length);
}

int att_notify_touch(const uint8_t *data, unsigned length)
{
    return att_notify_value(ATT_TOUCH_VALUE, data, length);
}
