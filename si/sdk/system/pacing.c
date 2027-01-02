#include "system/pacing.h"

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

void pacing_set_le_outstanding(uint8_t value)
{
    pacing_values.le_outstanding = value;
}

void pacing_set_outstanding(uint8_t value)
{
    pacing_values.outstanding = value;
}

void pacing_clear_counts(void)
{
    pacing_values.sent = 0;
    pacing_values.completed = 0;
}
