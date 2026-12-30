#include "driver/charger.h"
#include "cpu/br23/charger_state.h"
#include "driver/p33.h"
#include "driver/wakeup.h"
#include "cpu/br23/wake_source.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"
#include <stdbool.h>

ChargerState charger_state;

/* The last stable state of the 5 V input. */
enum { PRESENT = 1, ABSENT = 2, KEEP = 4 };

/* Periods of the high-priority timer before a state counts as stable. */
enum { INPUT_SAMPLES = 50, FULL_SAMPLES = 25, OFF_SAMPLES = 10 };

/* Stop polling only after a stable transition. The wake handlers share
 * the word-sized timer handles, but the timer service uses 16-bit IDs. */
static void input_present(void)
{
    charge_input_power(1);
    charger_state.online = 1;
    charger_state.input_samples = 0;
    usr_timer_del(charger_state.input_timer);
    charger_state.input_timer = 0;
    if (charger_state.input_state & PRESENT)
        return;
    charger_state.input_state = PRESENT;
    charger_notify(CHARGE_INPUT);
    chg_reg_set(P3_CHG_CON0, P33_FIELD(CHARGE_BANDGAP), 0);
    chg_reg_set(P3_CHG_CON0, P33_FIELD(CHARGE_ENABLE), 0);
    charger_notify(CHARGE_START);
    P33_CON_SET(P3_LVCMP_CON, P33_FIELD(SUPPLY_FALLING), 1);
    P33_CON_SET(P3_LDO5V_CON, P33_FIELD(SUPPLY_FALLING), 1);
    power_wakeup_index_disable(WAKE_CHARGER);
}

static void input_absent(void)
{
    charger_state.online = 0;
    charger_state.off_samples = 0;
    usr_timer_del(charger_state.input_timer);
    charger_state.input_timer = 0;
    if (charger_state.input_state & ABSENT)
        return;
    charger_state.input_state = ABSENT;
    chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_ENABLE), 0);
    chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_EDGE_DETECT), 0);
    chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 0);
    chg_reg_set(P3_CHG_CON0, P33_FIELD(CHARGE_BANDGAP), 0);
    chg_reg_set(P3_CHG_CON0, P33_FIELD(CHARGE_ENABLE), 0);
    chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_CLEAR), 1);
    charger_notify(CHARGE_CLOSE);
    P33_CON_SET(P3_LVCMP_CON, P33_FIELD(SUPPLY_FALLING), 0);
    P33_CON_SET(P3_LDO5V_CON, P33_FIELD(SUPPLY_FALLING), 0);
    charger_notify(CHARGE_OFF);
    power_wakeup_index_disable(WAKE_CHARGER);
}

static void input_keep(void)
{
    charger_state.online = 1;
    charge_input_power(0);
    charger_state.keep_samples = 0;
    usr_timer_del(charger_state.input_timer);
    charger_state.input_timer = 0;
    if (charger_state.input_state & KEEP)
        return;
    charger_state.input_state = KEEP;
    P33_CON_SET(P3_LVCMP_CON, P33_FIELD(SUPPLY_FALLING), 0);
    P33_CON_SET(P3_LDO5V_CON, P33_FIELD(SUPPLY_FALLING), 1);
    power_wakeup_index_enable(WAKE_CHARGER);
    if (charger_state.config->ldo5v_off_filter)
        charger_notify(CHARGE_KEEP);
}

static void ldo5v_detect(void *argument)
{
    (void)argument;
    if (p33_rx_1byte(P3_LVCMP_CON) & SUPPLY_DETECTED) {
        charger_state.off_samples = 0;
        charger_state.keep_samples = 0;
        if (charger_state.input_samples < INPUT_SAMPLES)
            charger_state.input_samples++;
        else
            input_present();
    } else if (!(p33_rx_1byte(P3_LDO5V_CON) & SUPPLY_DETECTED)) {
        charge_input_power(0);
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

static void charge_full_detect_pre(void *argument)
{
    (void)argument;
    local_irq_disable();
    chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 1);
    uint8_t source = p33_rx_1byte(P3_WKUP_SRC);
    chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 0);
    if (source & WAKE_BY_FULL)
        chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_WAKE_CLEAR), 1);
    local_irq_enable();

    if ((source & WAKE_BY_FULL) && (p33_rx_1byte(P3_LVCMP_CON) & SUPPLY_DETECTED)) {
        charger_state.full_retry = 0;
        if (charger_state.full_samples < FULL_SAMPLES) {
            charger_state.full_samples++;
        } else {
            charger_state.full_samples = 0;
            usr_timer_del(charger_state.full_timer);
            charger_state.full_timer = 0;
            charger_notify(CHARGE_FULL);
        }
    } else {
        charger_state.full_samples = 0;
        if (charger_state.full_retry) {
            charger_state.full_retry = 0;
            usr_timer_del(charger_state.full_timer);
            charger_state.full_timer = 0;
            chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_EDGE_DETECT), 1);
            chg_reg_set(P3_CHG_WKUP, P33_FIELD(CHARGE_LEVEL_DETECT), 1);
        } else {
            charger_state.full_retry = 1;
        }
    }
}

void sub_wakeup_isr(void)
{
    if (!charger_state.input_timer)
        charger_state.input_timer = usr_timer_add(NULL, ldo5v_detect, HIGH_TICK_MS, 1);
}

void charge_wakeup_isr(void)
{
    if (!charger_state.full_timer)
        charger_state.full_timer = usr_timer_add(NULL, charge_full_detect_pre, HIGH_TICK_MS, 1);
}

uint8_t get_charge_online_flag(void)
{
    return charger_state.online;
}
