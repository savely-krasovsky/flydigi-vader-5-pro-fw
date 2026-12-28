#include "control/reconnect.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"

enum { RECONNECT_WINDOW = 600 };

uint16_t reconnect_window(uint8_t requested)
{
    return requested ? RECONNECT_WINDOW : 0;
}

void reconnect_if_requested(uint8_t requested)
{
    /* A disabled window still includes tick zero on timer wrap. */
    if (!requested)
        return;
    /* A radio callback can change mode between the two samples. */
    const volatile Controller *pad = &controller;
    uint32_t flags = pad->flags;
    uint8_t mode = pad->mode;
    if (!(flags & SWITCH_PAGE) && mode != MODE_FLASHPLAY)
        bluetooth_connect();
}
