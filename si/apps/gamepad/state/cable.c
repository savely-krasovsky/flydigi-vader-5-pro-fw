#include "apps/gamepad/state/cable.h"
#include <stdint.h>

static CableState cable_values;

const CableState *cable_state(void)
{
    return &cable_values;
}

void cable_set_linked(uint8_t value)
{
    cable_values.linked = value;
}

void cable_set_phase(uint8_t value)
{
    cable_values.phase = value;
}
