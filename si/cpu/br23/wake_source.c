#include "cpu/br23/wake_source.h"
#include "driver/charger.h"
#include "driver/charger_detect.h"
#include "cpu/br23/charger_state.h"
#include "driver/p33.h"
#include "cpu/br23/wakeup_state.h"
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

static uint8_t acknowledge_pins(void)
{
    uint8_t attributes = 0;
    uint8_t pending = p33_read(P3_WKUP_PND);
    if (!pending)
        return 0;
    for (uint8_t i = 0; i < WAKE_CHANNELS; i++) {
        if (pending & (1u << i)) {
            p33_write(P3_WKUP_CPND, 1u << i);
            attributes |= wake_pins[i].attributes;
        }
    }
    return attributes;
}

unsigned collect_sources(void)
{
    uint8_t source = p33_read(P3_WKUP_SRC);
    uint8_t attributes = 0;
    if (source & WAKE_BY_PORT)
        attributes |= acknowledge_pins();
    if (source & WAKE_BY_SUPPLY) {
        if (p33_read(P3_WKUP_SUB) & WAKE_BY_LVCMP)
            p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_CLEAR), 1);
        if (p33_read(P3_WKUP_SUB) & WAKE_BY_LDO5V)
            p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_CLEAR), 1);
        if (p33_read(P3_WKUP_SUB) & WAKE_BY_L5DEM)
            p33_update(P3_L5DEM_CON, P33_FIELD(SUPPLY_CLEAR), 1);
        /* The registered addresses only tell that the charger is ready.
         * Each event has a fixed callback. */
        if (wake_handlers.input)
            charger_input_wake();
        attributes |= input_attributes;
    }
    if (source & WAKE_BY_FULL) {
        charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_CLEAR), 1);
        charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_EDGE_DETECT), 0);
        charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 0);
        if (wake_handlers.full)
            charger_full_wake();
        attributes |= charge_attributes;
    }
    if (source & WAKE_BY_FAULT) {
        trace_context();
        for (;;) {
        }
    }
    return attributes;
}
