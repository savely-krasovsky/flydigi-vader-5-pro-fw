#ifndef SI_BLUETOOTH_NOTIFICATION_H
#define SI_BLUETOOTH_NOTIFICATION_H

#include "bluetooth/channels.h"
#include "bluetooth/controller.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"
#include "system/heap.h"

enum { ATT_NOTIFY = 0x1b, ATT_TOUCH_VALUE = 0x17, ATT_INPUT_VALUE = 0x27, ATT_BUFFER_SIZE = 512 };

typedef struct {
    uint8_t type, handle[2], acl_size[2], size[2], channel[2], opcode, attribute[2];
    uint8_t value[];
} AttNotification;

_Static_assert(offsetof(AttNotification, value) == 12, "H4 ACL notification");

static inline int att_notify_value(uint8_t attribute, const uint8_t *data, unsigned length)
{
    uint8_t *value = malloc(ATT_BUFFER_SIZE);
    for (unsigned i = 0; i < length; i++)
        value[i] = data[i];
    AttNotification *packet = malloc(ATT_BUFFER_SIZE);
    /* The input path checks the subscription after both allocations.
     * Only the first buffer is released when the subscription is off. */
    if (attribute == ATT_TOUCH_VALUE || controller.le_subscribed) {
        packet->type = HCI_ACL;
        const uint8_t *handle = (const uint8_t *)&controller.le_handle.value;
        packet->handle[0] = handle[0];
        packet->handle[1] = handle[1] | HCI_ACL_FIRST;
        packet->acl_size[0] = length + 7;
        packet->acl_size[1] = 0;
        packet->size[0] = length + 3;
        packet->size[1] = 0;
        const uint8_t *channel = (const uint8_t *)&controller.att_channel;
        packet->channel[0] = channel[0];
        packet->channel[1] = channel[1];
        packet->opcode = ATT_NOTIFY;
        packet->attribute[0] = attribute;
        packet->attribute[1] = 0;
        /* SI clears the high byte of the 16-bit length for the second
         * copy only. Both header lengths have their own byte wrap. */
        unsigned payload_size = length & ~0xff00u;
        for (unsigned i = 0; i < payload_size; ++i)
            packet->value[i] = value[i];
        /* LE consumes the ACL length in the header. The separate size
         * argument observed at the router is one byte shorter. */
        controller_route_acl((const uint8_t *)packet + 1, packet->acl_size[0] + 3);
        free(packet);
    }
    free(value);
    return 0;
}

int att_notify_input(const uint8_t *data, unsigned length);
int att_notify_touch(const uint8_t *data, unsigned length);

#endif
