#include "system/indicator.h"
#include "system/flags.h"
#include <stdint.h>

static IndicatorState indicator_values;

/* The board's indicator hook samples the shared report and link flags
 * without driving a local LED on this model. */
void indicator_refresh(void)
{
    if (!report_flags_test(1u << 9))
        (void)link_flags();
}

void indicator_advance(void)
{
    /* Both ends publish the shifted mask before correcting it and
     * changing direction. */
    if (indicator_values.reverse) {
        uint8_t next = indicator_values.mask >> 1;
        indicator_values.mask = next;
        if (!next) {
            indicator_values.mask = 2;
            indicator_values.reverse = 0;
        }
    } else {
        uint8_t next = indicator_values.mask << 1;
        indicator_values.mask = next;
        if (next == 16) {
            indicator_values.mask = 4;
            indicator_values.reverse = 1;
        }
    }
}

bool indicator_paused(void)
{
    return indicator_values.mode & 1;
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
