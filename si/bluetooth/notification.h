#ifndef SI_BLUETOOTH_NOTIFICATION_H
#define SI_BLUETOOTH_NOTIFICATION_H

#include <stdint.h>

int att_notify_input(const uint8_t *data, unsigned length);
int att_notify_touch(const uint8_t *data, unsigned length);

#endif
