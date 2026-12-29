#include "system/pacing.h"
#include <stdbool.h>

static PacingState pacing_values;

const PacingState *pacing_state(void)
{
    return &pacing_values;
}

void pacing_set_completed(uint32_t value)
{
    pacing_values.completed = value;
}

void pacing_set_sent(uint32_t value)
{
    pacing_values.sent = value;
}

void pacing_set_pending(uint8_t value)
{
    pacing_values.pending = value;
}

void pacing_set_delay(uint8_t value)
{
    pacing_values.delay = value;
}

void pacing_set_interval(uint8_t value)
{
    pacing_values.interval = value;
}

void pacing_set_le_outstanding(uint8_t value)
{
    pacing_values.le_outstanding = value;
}

void pacing_set_outstanding(uint8_t value)
{
    pacing_values.outstanding = value;
}

void pacing_set_pause_count(uint32_t value)
{
    pacing_values.pause_count = value;
}

void pacing_set_paused(uint8_t value)
{
    pacing_values.paused = value;
}

void pacing_set_timeout(int32_t value)
{
    pacing_values.timeout = value;
}

bool pacing_count_delay(void)
{
    return pacing_values.delay && !--pacing_values.delay;
}

void pacing_clear_counts(void)
{
    pacing_values.sent = 0;
    pacing_values.completed = 0;
}
