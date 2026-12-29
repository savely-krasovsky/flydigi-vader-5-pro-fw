#include "apps/gamepad/lighting/indicator.h"
#include "apps/gamepad/state/flags.h"
#include <stdint.h>

static IndicatorState indicator_values;

/* This model has no player lights, so only the reads of the flags are left. */
void indicator_refresh(void)
{
    enum { UNKNOWN = 1u << 9 }; /* Nothing sets it in this image. */
    if (!report_flags_test(UNKNOWN))
        (void)link_flags();
}

/* Move the light one place, back from either end. */
void indicator_advance(void)
{
    enum { FIRST = 1u << 0, LAST = 1u << 3 };
    if (indicator_values.reverse) {
        uint8_t next = indicator_values.mask >> 1;
        indicator_values.mask = next;
        if (!next) {
            indicator_values.mask = FIRST << 1;
            indicator_values.reverse = 0;
        }
    } else {
        uint8_t next = indicator_values.mask << 1;
        indicator_values.mask = next;
        if (next == LAST << 1) {
            indicator_values.mask = LAST >> 1;
            indicator_values.reverse = 1;
        }
    }
}

bool indicator_paused(void)
{
    enum { PAUSED = 1u << 0 };
    return indicator_values.mode & PAUSED;
}

const IndicatorState *indicator_state(void)
{
    return &indicator_values;
}

void indicator_set_profile_mask(uint8_t value)
{
    indicator_values.profile_mask = value;
}

void indicator_set_mode(uint8_t value)
{
    indicator_values.mode = value;
}

void indicator_set_mask(uint8_t value)
{
    indicator_values.mask = value;
}

void indicator_set_reverse(uint8_t value)
{
    indicator_values.reverse = value;
}
