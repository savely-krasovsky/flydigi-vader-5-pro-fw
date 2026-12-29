#include "apps/gamepad/state/mode_state.h"
#include <stdint.h>

static ModeState mode_values;

const ModeState *mode_state(void)
{
    return &mode_values;
}

void mode_state_set_flags(uint32_t value)
{
    mode_values.flags = value;
}

void mode_state_set_request(uint8_t value)
{
    mode_values.request = value;
}

void mode_state_set_pending(uint32_t value)
{
    mode_values.pending = value;
}

void mode_state_set_mode(uint8_t value)
{
    mode_values.mode = value;
}

void mode_state_set_hold(uint8_t value)
{
    mode_values.hold = value;
}
