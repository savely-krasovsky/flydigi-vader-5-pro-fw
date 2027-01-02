#ifndef SI_BLUETOOTH_NOTIFICATION_H
#define SI_BLUETOOTH_NOTIFICATION_H

#include <stdint.h>

enum { ATT_NOTIFY = 0x1b };
typedef enum { ATT_IF_SUBSCRIBED, ATT_ALWAYS } AttNotifyPolicy;

int att_notify_value(uint8_t attribute, const uint8_t *data, unsigned length,
                     AttNotifyPolicy policy);

#endif
