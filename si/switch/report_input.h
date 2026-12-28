#ifndef SI_SWITCH_REPORT_INPUT_H
#define SI_SWITCH_REPORT_INPUT_H

#include "driver/charger.h"
#include "driver/charger_detect.h"
#include "input/reports.h"
#include "switch/report.h"
#include "system/battery.h"

/* Both periodic reports sample the filtered charger state. Subcommand
 * replies use the raw status and do not share this battery bit. */
static inline void switch_fill_input(SwitchReport *report)
{
    report->timestamp = battery_state()->sample_time;
    report->battery = battery_state()->code;
    uint8_t *input = (uint8_t *)&report->input;
    const uint8_t *state = (const uint8_t *)&gamepad_reports()->switch_input;
    for (unsigned i = 0; i < sizeof report->input; ++i)
        input[i] = state[i];
    if (charger_active()) {
        report->input.shared |= 0x80;
        if (battery_state()->charge_level == 1)
            report->battery |= 0x10;
    }
}

#endif
