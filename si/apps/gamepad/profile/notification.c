#include "apps/gamepad/profile/notification.h"
#include "include_lib/btstack/notification.h"

/* The touch report bypasses the subscription check. The serial profile
 * and Flashplay both use the input characteristic. */
enum { ATT_TOUCH_VALUE = 23, ATT_INPUT_VALUE = 39 };

int att_notify_input(const uint8_t *data, unsigned length)
{
    return att_notify_value(ATT_INPUT_VALUE, data, length, ATT_IF_SUBSCRIBED);
}

int att_notify_touch(const uint8_t *data, unsigned length)
{
    return att_notify_value(ATT_TOUCH_VALUE, data, length, ATT_ALWAYS);
}
