#include "switch/rumble.h"
#include "reconstruction/ram.h"

#pragma code_seg(".text.switch.reports")

void switch_rumble_receive(const uint8_t *data)
{
    uint8_t *out = (uint8_t *)&controller.switch_rumble;
    if (controller.switch_usb) {
        for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
            out[i] = data[i];
    } else {
        for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
            out[i] = data[i + SWITCH_ACL_PREFIX];
    }
    switch_rumble_apply();
}
