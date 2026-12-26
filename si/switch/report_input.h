#ifndef SI_SWITCH_REPORT_INPUT_H
#define SI_SWITCH_REPORT_INPUT_H

#include "switch/report.h"
#include "reconstruction/ram.h"

/* Both periodic reports sample the filtered charger state. Subcommand
 * replies use the raw status and do not share this battery bit. */
static inline void switch_fill_input(SwitchReport *report)
{
    report->timestamp = controller.sample_time;
    report->battery = controller.battery_code;
    uint8_t *input = (uint8_t *)&report->input;
    const uint8_t *state = (const uint8_t *)&controller.switch_input;
    for (unsigned i = 0; i < sizeof report->input; ++i)
        input[i] = state[i];
    if (controller.charge_active) {
        report->input.shared |= 0x80;
        if (controller.charge_level == 1)
            report->battery |= 0x10;
    }
}

#endif
