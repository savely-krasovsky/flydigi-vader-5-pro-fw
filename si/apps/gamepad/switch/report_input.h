#ifndef SI_SWITCH_REPORT_INPUT_H
#define SI_SWITCH_REPORT_INPUT_H

#include "driver/charger_detect.h"
#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/switch/report.h"
#include "apps/gamepad/power/battery.h"

/* SwitchState.shared while the pad charges, as in a charging grip. */
enum { CHARGING_GRIP = 0x80 };
/* A bit of the battery byte of a report. */
enum { BATTERY_CHARGING = 0x10 };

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
        report->input.shared |= CHARGING_GRIP;
        if (battery_state()->charge_level == CHARGE_LEVEL_CHARGING)
            report->battery |= BATTERY_CHARGING;
    }
}

#endif
