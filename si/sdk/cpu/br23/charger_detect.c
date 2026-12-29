#include "driver/charger_detect.h"
#include "driver/charger.h"
#include "cpu/br23/charger_state.h"
#include "driver/p33.h"
#include "driver/regulator.h"
#include "driver/wakeup.h"
#include "cpu/br23/wakeup_state.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"
#include <stdbool.h>

ChargerState charger_state;

/* The last stable state of the 5 V input. */
enum { PRESENT = 1, ABSENT = 2, KEEP = 4 };

/* Periods of the high-priority timer before a state counts as stable. */
enum { INPUT_SAMPLES = 50, FULL_SAMPLES = 25, OFF_SAMPLES = 10 };

void wake_disable_charger(void)
{
    const uint8_t others = (uint8_t)~(1u << WAKE_CHARGER);
    wake_clear(WAKE_CHARGER);
    p33_and(P3_WKUP_EN, others);
    wake_mask &= others;
}

/* Stop polling only after a stable transition. The wake handlers share
 * the word-sized timer handles, but the timer service uses 16-bit IDs. */
static void input_present(void)
{
    charger_state.input_power = 1;
    charger_state.active = 1;
    charger_state.online = 1;
    charger_state.input_samples = 0;
    timer_high_cancel(charger_state.input_timer);
    charger_state.input_timer = 0;
    if (charger_state.input_state & PRESENT)
        return;
    charger_state.input_state = PRESENT;
    charger_notify(CHARGE_INPUT);
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_BANDGAP), 0);
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_ENABLE), 0);
    charger_notify(CHARGE_START);
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_FALLING), 1);
    p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_FALLING), 1);
    wake_disable_charger();
}

static void input_absent(void)
{
    charger_state.online = 0;
    charger_state.off_samples = 0;
    timer_high_cancel(charger_state.input_timer);
    charger_state.input_timer = 0;
    if (charger_state.input_state & ABSENT)
        return;
    charger_state.input_state = ABSENT;
    charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_ENABLE), 0);
    charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_EDGE_DETECT), 0);
    charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 0);
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_BANDGAP), 0);
    charger_update(P3_CHG_CON0, P33_FIELD(CHARGE_ENABLE), 0);
    charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_CLEAR), 1);
    p33_and(P3_ANA_KEEP, (uint8_t)~KEEP_PDIO);
    regulator_select(POWER_KEEP);
    charger_notify(CHARGE_CLOSE);
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_FALLING), 0);
    p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_FALLING), 0);
    charger_notify(CHARGE_OFF);
    wake_disable_charger();
}

static void input_keep(void)
{
    charger_state.online = 1;
    charger_state.input_power = 0;
    charger_state.active = 0;
    charger_state.keep_samples = 0;
    timer_high_cancel(charger_state.input_timer);
    charger_state.input_timer = 0;
    if (charger_state.input_state & KEEP)
        return;
    charger_state.input_state = KEEP;
    p33_update(P3_LVCMP_CON, P33_FIELD(SUPPLY_FALLING), 0);
    p33_update(P3_LDO5V_CON, P33_FIELD(SUPPLY_FALLING), 1);
    wake_enable(WAKE_CHARGER);
    if (charger_state.config->ldo5v_off_filter)
        charger_notify(CHARGE_KEEP);
}

void charger_sample_input(void *argument)
{
    (void)argument;
    if (p33_read(P3_LVCMP_CON) & SUPPLY_DETECTED) {
        charger_state.off_samples = 0;
        charger_state.keep_samples = 0;
        if (charger_state.input_samples < INPUT_SAMPLES)
            charger_state.input_samples++;
        else
            input_present();
    } else if (!(p33_read(P3_LDO5V_CON) & SUPPLY_DETECTED)) {
        charger_state.input_power = 0;
        charger_state.active = 0;
        charger_state.keep_samples = charger_state.input_samples = 0;
        if (charger_state.off_samples < charger_state.config->ldo5v_off_filter + OFF_SAMPLES)
            charger_state.off_samples++;
        else
            input_absent();
    } else {
        /* The supply is present but below the battery comparator. */
        charger_state.input_samples = 0;
        charger_state.off_samples = 0;
        if (charger_state.keep_samples < INPUT_SAMPLES)
            charger_state.keep_samples++;
        else
            input_keep();
    }
}

void charger_sample_full(void *argument)
{
    (void)argument;
    interrupt_lock();
    charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 1);
    uint8_t source = p33_read(P3_WKUP_SRC);
    charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 0);
    if (source & WAKE_BY_FULL)
        charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_CLEAR), 1);
    interrupt_unlock();

    if ((source & WAKE_BY_FULL) && (p33_read(P3_LVCMP_CON) & SUPPLY_DETECTED)) {
        charger_state.full_retry = 0;
        if (charger_state.full_samples < FULL_SAMPLES) {
            charger_state.full_samples++;
        } else {
            charger_state.full_samples = 0;
            timer_high_cancel(charger_state.full_timer);
            charger_state.full_timer = 0;
            charger_notify(CHARGE_FULL);
        }
    } else {
        charger_state.full_samples = 0;
        if (charger_state.full_retry) {
            charger_state.full_retry = 0;
            timer_high_cancel(charger_state.full_timer);
            charger_state.full_timer = 0;
            charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_EDGE_DETECT), 1);
            charger_update(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 1);
        } else {
            charger_state.full_retry = 1;
        }
    }
}

bool charger_online(void)
{
    return charger_state.online;
}

bool charger_input_present(void)
{
    return charger_state.input_power;
}

bool charger_active(void)
{
    return charger_state.active;
}
