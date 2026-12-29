#include "apps/gamepad/state/report_timing.h"

static ReportTiming report_values;

const ReportTiming *report_timing(void)
{
    return &report_values;
}

void report_set_interval(uint8_t value)
{
    report_values.interval = value;
}

void report_set_delay(uint8_t value)
{
    report_values.delay = value;
}

void report_set_pending(uint8_t value)
{
    report_values.pending = value;
}

void report_set_paused(uint8_t value)
{
    report_values.paused = value;
}

void report_set_timeout(int32_t value)
{
    report_values.timeout = value;
}

void report_set_pause_count(uint32_t value)
{
    report_values.pause_count = value;
}

bool report_count_delay(void)
{
    return report_values.delay && !--report_values.delay;
}
