#include "driver/charger_start.h"
#include "driver/boot.h"
#include "driver/br23.h"
#include "driver/charger.h"
#include "driver/charger_detect.h"
#include "driver/charger_state.h"
#include "driver/clock_lookup.h"
#include "driver/p33.h"
#include "driver/wake_handlers.h"
#include "driver/wakeup.h"
#include "kernel/fault.h"
#include "kernel/timer.h"

enum { DETECT = 1u << 5, LDO_INPUT = 63, CHARGER_WAKE = 7 };

/* Level 8 selects the 4.2 V reference. The reserved eFuse value
 * 15 selects the nominal level instead of a calibrated one. */
static uint8_t voltage_code(void)
{
    enum { NOMINAL = 8, MAX_CODE = 15 };
    unsigned trim = battery_trim();
    if (trim == MAX_CODE)
        trim = NOMINAL;
    uint8_t target = charger_state.config->full_voltage;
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
    enum { CLEAR = 1u << 14, PENDING = 1u << 15, SAMPLES = 20, THRESHOLD = 6 };
    uint8_t present = 0;
    for (uint8_t i = 0; i < SAMPLES; i++) {
        if ((p33_read(P3_LVCMP_CON) & DETECT) || (p33_read(P3_LDO5V_CON) & DETECT))
            present++;

        /* Timer 0 supplies the 1 ms interval before the scheduler starts. */
        TIMER0->control = CLEAR;
        TIMER0->count = 0;
        TIMER0->period = clock_lookup("timer") / 1000000 * 1000;
        TIMER0->control = 9;
        while (!(TIMER0->control & PENDING)) {
        }
        TIMER0->control = CLEAR;
    }
    return present >= THRESHOLD;
}

int charger_start(const struct DeviceNode *node, const void *config)
{
    (void)node;
    /* Wake interrupts and sample timers share the online and ready flags. */
    charger_state.config = config;
    if (!config)
        cpu_assert_debug();
    charger_state.active = 0;
    p33_write(P3_CHG_CON0, charger_control);
    p33_write(P3_CHG_CON1, charger_state.control1);
    p33_write(P3_CHG_CON2, charger_state.control2);
    p33_write(P3_CHG_WKUP, charger_state.wakeup);
    charger_state.ready = 0;
    charger_state.online = 0;
    charger_update(P3_CHG_CON0, 1, 1, 0);
    charger_update(P3_CHG_CON0, 0, 1, 0);

    p33_update(P3_L5V_CON0, 0, 1, charger_state.config->pulldown);
    /* Enable the two rising-edge sources and clear pending edges before
     * arming wakeup. LVCMP uses the VDD50 reference. */
    p33_update(P3_LDO5V_CON, 0, 1, 1);
    p33_update(P3_LDO5V_CON, 1, 1, 0);
    p33_update(P3_LDO5V_CON, 6, 1, 1);
    p33_update(P3_LDO5V_CON, 3, 1, 1);
    p33_update(P3_LVCMP_CON, 0, 1, 1);
    p33_update(P3_LVCMP_CON, 1, 1, 0);
    p33_update(P3_LVCMP_CON, 6, 1, 1);
    p33_update(P3_LVCMP_CON, 3, 1, 1);
    p33_update(P3_LVCMP_CON, 4, 1, 0);

    charger_update(P3_CHG_CON1, 0, 4, voltage_code());
    charger_update(P3_CHG_CON2, 4, 3, charger_state.config->full_current);
    charger_update(P3_CHG_CON1, 4, 4, charger_state.config->current);

    WakePin input;
    input.pull = 0;
    input.falling = 0;
    input.attributes = 0;
    input.pin = LDO_INPUT;
    wake_pin_configure(CHARGER_WAKE, &input);
    wake_disable_charger();
    charger_state.online = 0;
    if (detect_input())
        charger_state.online = 1;
    if (charger_state.online) {
        if (!charger_state.input_timer)
            charger_state.input_timer = timer_high_poll(charger_sample_input);
    } else {
        charger_update(P3_CHG_WKUP, 6, 1, 1);
    }

    wake_handlers.full = charger_full_wake;
    wake_handlers.input = charger_input_wake;
    charger_update(P3_CHG_CON0, 1, 1, 0);
    charger_update(P3_CHG_CON0, 0, 1, 0);
    charger_state.ready = 1;
    return 0;
}
