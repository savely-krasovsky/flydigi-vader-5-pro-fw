#include "bluetooth/notification.h"
#include "bluetooth/channels.h"
#include "bluetooth/controller.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include <string.h>

enum { ATT_NOTIFY = 0x1b, TOUCH_VALUE = 0x17, INPUT_VALUE = 0x27, BUFFER_SIZE = 512 };

typedef struct {
    uint8_t type, handle[2], acl_size[2], size[2], channel[2], opcode, attribute[2];
    uint8_t value[];
} Notification;

_Static_assert(offsetof(Notification, value) == 12, "H4 ACL notification");

static int notify(uint8_t attribute, const uint8_t *data, unsigned length)
{
    uint8_t *value = malloc(BUFFER_SIZE);
    memcpy(value, data, length);
    Notification *packet = malloc(BUFFER_SIZE);
    /* The input path checks the subscription after both allocations.
     * Only the first buffer is released when the subscription is off. */
    if (attribute == TOUCH_VALUE || controller.le_subscribed) {
        packet->type = HCI_ACL;
        packet->handle[0] = controller.le_handle.value;
        packet->handle[1] = (controller.le_handle.value >> 8) | HCI_ACL_FIRST;
        packet->acl_size[0] = length + 7;
        packet->acl_size[1] = 0;
        packet->size[0] = length + 3;
        packet->size[1] = 0;
        packet->channel[0] = controller.att_channel;
        packet->channel[1] = controller.att_channel >> 8;
        packet->opcode = ATT_NOTIFY;
        packet->attribute[0] = attribute;
        packet->attribute[1] = 0;
        memcpy(packet->value, value, length);
        /* LE consumes the ACL length in the header. The separate size
         * argument observed at the router is one byte shorter. */
        controller_route_acl((const uint8_t *)packet + 1, packet->acl_size[0] + 3);
        free(packet);
    }
    free(value);
    return 0;
}

int att_notify_input(const uint8_t *data, unsigned length)
{
    return notify(INPUT_VALUE, data, length);
}

int att_notify_touch(const uint8_t *data, unsigned length)
{
    return notify(TOUCH_VALUE, data, length);
}
