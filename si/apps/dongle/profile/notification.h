#ifndef SI_PROFILE_NOTIFICATION_H
#define SI_PROFILE_NOTIFICATION_H

#include <stdint.h>

/* Both return 0. The input goes out only to a central that has subscribed. */
int att_notify_input(const uint8_t *data, unsigned length);
int att_notify_touch(const uint8_t *data, unsigned length);

#endif
