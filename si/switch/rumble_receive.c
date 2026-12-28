#include "switch/rumble.h"
#include "switch/session_state.h"

void switch_rumble_receive(const uint8_t *data)
{
    uint8_t *out = (uint8_t *)&switch_session.rumble;
    if (switch_session.usb) {
        for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
            out[i] = data[i];
    } else {
        for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
            out[i] = data[i + SWITCH_ACL_PREFIX];
    }
    switch_rumble_apply();
}
