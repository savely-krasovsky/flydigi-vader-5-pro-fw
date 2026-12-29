#include "driver/charger_start.h"
#include "driver/boot.h"
#include "driver/br23.h"
#include "driver/charger.h"
#include "driver/charger_detect.h"
#include "cpu/br23/charger_state.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/p33.h"
#include "cpu/br23/wake_source.h"
#include "driver/wakeup.h"
#include "kernel/fault.h"
#include "kernel/timer.h"

/* The eFuse holds the code at which this chip gives 4.2 V. The reserved value
 * MAX_CODE selects the nominal code instead of a calibrated one. */
static uint8_t voltage_code(void)
{
    enum { NOMINAL = CHARGE_FULL_V_4202, MAX_CODE = 15 };
    unsigned trim = battery_trim();
    if (trim == MAX_CODE)
        trim = NOMINAL;
    uint8_t target = charger_state.config->charge_full_V;
    uint16_t code;
    uint8_t delta;
    if (target >= NOMINAL) {
        delta = target - NOMINAL;
        code = trim + delta;
        /* Only the low byte is tested before saturating the four-bit field. */
        if ((uint8_t)code > MAX_CODE)
            code = MAX_CODE;
    } else {
        delta = NOMINAL - target;
        if (trim >= delta)
            code = trim - delta;
        else
            code = 0;
    }
    return code;
}

static bool detect_input(void)
{
    enum { SAMPLES = 20, THRESHOLD = 6, SAMPLE_US = 1000 };
    uint8_t present = 0;
    for (uint8_t i = 0; i < SAMPLES; i++) {
        if ((p33_read(P3_LVCMP_CON) & SUPPLY_DETECTED) ||
            (p33_read(P3_LDO5V_CON) & SUPPLY_DETECTED))
            present++;

        /* Timer 0 supplies the 1 ms interval before the scheduler starts. */
        TIMER0->control = TIMER_CLEAR;
        TIMER0->count = 0;
        TIMER0->period = clk_get("timer") / 1000000 * SAMPLE_US;
        TIMER0->control = TIMER_COUNT | TIMER_FROM_CRYSTAL;
        while (!(TIMER0->control & TIMER_ELAPSED)) {
        }
        TIMER0->control = TIMER_CLEAR;
    }
    return present >= THRESHOLD;
}

static void write_shadows(void)
{
    p33_write(P3_CHG_CON0, charger_control);
    p33_write(P3_CHG_CON1, charger_state.control1);
    p33_write(P3_CHG_CON2, charger_state.control2);
    p33_write(P3_CHG_WKUP, charger_state.wakeup);
}

static void start_comparators(void)
{
    p33_update(P3_L5V_CON0, P33_FIELD(SUPPLY_LOAD_ENABLE), charger_state.config->ldo5v_pulldown_en);
    /* Enable the two rising-edge sources and clear pending edges before
     * arming wakeup. LVCMP uses the VDD50 reference. */
    p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_ENABLE), 1);
    p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_FALLING), 0);
    p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_CLEAR), 1);
    p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_EDGE_WAKE), 1);
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_ENABLE), 1);
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_FALLING), 0);
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_CLEAR), 1);
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_EDGE_WAKE), 1);
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_REFERENCE), 0);
}

static int charger_start(const DeviceNode *node, const void *config)
{
    (void)node;
    /* Wake interrupts and sample timers share the online and ready flags. */
    charger_state.config = config;
    if (!config)
        cpu_assert_debug();
    charger_state.active = 0;
    write_shadows();
    charger_state.ready = 0;
    charger_state.online = 0;
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_BANDGAP), 0);
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_ENABLE), 0);
    start_comparators();

    charger_update(P3_CHG_CON1, P33_FIELD(CHARGE_FULL_VOLTAGE), voltage_code());
    charger_update(P3_CHG_CON2, P33_FIELD(CHARGE_FULL_CURRENT),
                   charger_state.config->charge_full_mA);
    charger_update(P3_CHG_CON1, P33_FIELD(CHARGE_CURRENT), charger_state.config->charge_mA);

    WakePin input;
    input.pull = 0;
    input.falling = 0;
    input.attributes = 0;
    input.pin = WAKE_LDO_INPUT;
    wake_pin_configure(WAKE_CHARGER, &input);
    wake_disable_charger();
    charger_state.online = 0;
    if (detect_input())
        charger_state.online = 1;
    if (charger_state.online) {
        if (!charger_state.input_timer)
            charger_state.input_timer = timer_high_poll(charger_sample_input);
    } else {
        charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_CLEAR), 1);
    }

    wake_handlers.full = charger_full_wake;
    wake_handlers.input = charger_input_wake;
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_BANDGAP), 0);
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_ENABLE), 0);
    charger_state.ready = 1;
    return 0;
}

const DeviceOps charger_ops = {.init = charger_start};
