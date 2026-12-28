#ifndef SI_BLUETOOTH_NOTIFICATION_H
#define SI_BLUETOOTH_NOTIFICATION_H

#include <stddef.h>
#include <stdint.h>

enum { ATT_NOTIFY = 0x1b, ATT_TOUCH_VALUE = 0x17, ATT_INPUT_VALUE = 0x27, ATT_BUFFER_SIZE = 512 };

typedef struct {
    uint8_t type, handle[2], acl_size[2], size[2], channel[2], opcode, attribute[2];
    uint8_t value[];
} AttNotification;

_Static_assert(offsetof(AttNotification, value) == 12, "H4 ACL notification");

int att_notify_input(const uint8_t *data, unsigned length);
int att_notify_touch(const uint8_t *data, unsigned length);

#endif
