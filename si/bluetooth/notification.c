#include "bluetooth/notification.h"

int att_notify_input(const uint8_t *data, unsigned length)
{
    return att_notify_value(ATT_INPUT_VALUE, data, length);
}
