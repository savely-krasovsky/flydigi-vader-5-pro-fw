#include "apps/gamepad/reconnect.h"
#include "apps/gamepad/bt/connect.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"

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
    uint32_t flags = link_flags();
    uint8_t mode = mode_state()->mode;
    if (!(flags & SWITCH_PAGE) && mode != MODE_FLASHPLAY)
        bluetooth_connect();
}
