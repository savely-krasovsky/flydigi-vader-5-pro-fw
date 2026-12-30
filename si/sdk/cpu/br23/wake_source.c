#include "cpu/br23/wake_source.h"
#include "driver/charger.h"
#include "driver/p33.h"
#include "cpu/br23/wakeup_state.h"
#include "kernel/trace.h"

/* The charger registers both handlers after setting up the comparators. */
static struct {
    void (*volatile input)(void);
    void (*volatile full)(void);
} wake_handlers;

void charge_set_callback(void (*full)(void), void (*input)(void))
{
    wake_handlers.full = full;
    wake_handlers.input = input;
}

static uint8_t acknowledge_pins(void)
{
    uint8_t attributes = 0;
    uint8_t pending = p33_rx_1byte(P3_WKUP_PND);
    if (!pending)
        return 0;
    for (uint8_t i = 0; i < WAKE_CHANNELS; i++) {
        if (pending & (1u << i)) {
            p33_tx_1byte(P3_WKUP_CPND, 1u << i);
            attributes |= wake_pins[i].attributes;
        }
    }
    return attributes;
}

unsigned collect_sources(void)
{
    uint8_t source = p33_rx_1byte(P3_WKUP_SRC);
    uint8_t attributes = 0;
    if (source & WAKE_BY_PORT)
        attributes |= acknowledge_pins();
    if (source & WAKE_BY_SUPPLY) {
        if (p33_rx_1byte(P3_WKUP_SUB) & WAKE_BY_LVCMP)
            P33_CON_SET(P3_LVCMP_CON, P33_FIELD(SUPPLY_CLEAR), 1);
        if (p33_rx_1byte(P3_WKUP_SUB) & WAKE_BY_LDO5V)
            P33_CON_SET(P3_LDO5V_CON, P33_FIELD(SUPPLY_CLEAR), 1);
        if (p33_rx_1byte(P3_WKUP_SUB) & WAKE_BY_L5DEM)
            P33_CON_SET(P3_L5DEM_CON, P33_FIELD(SUPPLY_CLEAR), 1);
        /* The registered addresses only tell that the charger is ready.
         * Each event has a fixed callback. */
        if (wake_handlers.input)
            sub_wakeup_isr();
        attributes |= input_attributes;
    }
    if (source & WAKE_BY_FULL) {
        chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_CLEAR), 1);
        chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_EDGE_DETECT), 0);
        chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 0);
        if (wake_handlers.full)
            charge_wakeup_isr();
        attributes |= charge_attributes;
    }
    if (source & WAKE_BY_FAULT) {
        trace_context();
        for (;;) {
        }
    }
    return attributes;
}
