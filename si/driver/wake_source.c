#include "driver/wake_source.h"
#include "driver/charger.h"
#include "driver/charger_detect.h"
#include "driver/charger_state.h"
#include "driver/p33.h"
#include "driver/wake_handlers.h"
#include "kernel/timer.h"
#include "kernel/trace.h"

WakeHandlers wake_handlers;

void charger_input_wake(void)
{
    if (!charger_state.input_timer)
        charger_state.input_timer = timer_high_poll(charger_sample_input);
}

void charger_full_wake(void)
{
    if (!charger_state.full_timer)
        charger_state.full_timer = timer_high_poll(charger_sample_full);
}

unsigned collect_sources(void)
{
    uint8_t source = p33_read(P3_WKUP_SRC);
    uint8_t attributes = 0;
    if (source & 2) {
        uint8_t pending = p33_read(P3_WKUP_PND);
        if (pending) {
            for (uint8_t i = 0; i < 8; i++) {
                if (pending & (1u << i)) {
                    p33_write(P3_WKUP_CPND, 1u << i);
                    attributes |= wake_pins[i].attributes;
                }
            }
        }
    }
    if (source & 8) {
        if (p33_read(P3_WKUP_SUB) & 1)
            p33_update(P3_LVCMP_CON, 6, 1, 1);
        if (p33_read(P3_WKUP_SUB) & 2)
            p33_update(P3_LDO5V_CON, 6, 1, 1);
        if (p33_read(P3_WKUP_SUB) & 4)
            p33_update(P3_L5DEM_CON, 6, 1, 1);
        /* The BR23 image uses both registered addresses as presence
         * flags. Each event has a fixed charger callback. */
        if (wake_handlers.input)
            charger_input_wake();
        attributes |= input_attributes;
    }
    if (source & 64) {
        charger_update(P3_CHG_WKUP, 6, 1, 1);
        charger_update(P3_CHG_WKUP, 1, 1, 0);
        charger_update(P3_CHG_WKUP, 0, 1, 0);
        if (wake_handlers.full)
            charger_full_wake();
        attributes |= charge_attributes;
    }
    if (source & 128) {
        trace_context();
        for (;;) {
        }
    }
    return attributes;
}
