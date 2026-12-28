#include "driver/charger_detect.h"
#include "driver/charger.h"
#include "driver/charger_state.h"
#include "driver/p33.h"
#include "driver/regulator.h"
#include "driver/wake_source.h"
#include "driver/wakeup.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"
#include <stdbool.h>

ChargerState charger_state;

enum {
    PRESENT = 1,
    ABSENT = 2,
    KEEP = 4,
    DETECT = 1u << 5,
    FULL_WAKE = 1u << 6,
    INPUT_SAMPLES = 50,
    FULL_SAMPLES = 25,
    OFF_SAMPLES = 10
};

void wake_disable_charger(void)
{
    wake_clear(7);
    p33_and(P3_WKUP_EN, 0x7f);
    wake_mask &= 0x7f;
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
    charger_update(P3_CHG_CON0, 1, 1, 0);
    charger_update(P3_CHG_CON0, 0, 1, 0);
    charger_notify(CHARGE_START);
    p33_update(P3_LVCMP_CON, 1, 1, 1);
    p33_update(P3_LDO5V_CON, 1, 1, 1);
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
    charger_update(P3_CHG_WKUP, 4, 1, 0);
    charger_update(P3_CHG_WKUP, 1, 1, 0);
    charger_update(P3_CHG_WKUP, 0, 1, 0);
    charger_update(P3_CHG_CON0, 1, 1, 0);
    charger_update(P3_CHG_CON0, 0, 1, 0);
    charger_update(P3_CHG_WKUP, 6, 1, 1);
    p33_and(P3_ANA_KEEP, 0xbf);
    regulator_select(POWER_KEEP);
    charger_notify(CHARGE_CLOSE);
    p33_update(P3_LVCMP_CON, 1, 1, 0);
    p33_update(P3_LDO5V_CON, 1, 1, 0);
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
    p33_update(P3_LVCMP_CON, 1, 1, 0);
    p33_update(P3_LDO5V_CON, 1, 1, 1);
    wake_enable(7);
    if (charger_state.config->off_filter)
        charger_notify(CHARGE_KEEP);
}

void charger_sample_input(void *argument)
{
    (void)argument;
    if (p33_read(P3_LVCMP_CON) & DETECT) {
        charger_state.off_samples = 0;
        charger_state.keep_samples = 0;
        if (charger_state.input_samples < INPUT_SAMPLES)
            charger_state.input_samples++;
        else
            input_present();
    } else if (!(p33_read(P3_LDO5V_CON) & DETECT)) {
        charger_state.input_power = 0;
        charger_state.active = 0;
        charger_state.keep_samples = charger_state.input_samples = 0;
        if (charger_state.off_samples < charger_state.config->off_filter + OFF_SAMPLES)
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
    charger_update(P3_CHG_WKUP, 0, 1, 1);
    uint8_t source = p33_read(P3_WKUP_SRC);
    charger_update(P3_CHG_WKUP, 0, 1, 0);
    if (source & FULL_WAKE)
        charger_update(P3_CHG_WKUP, 6, 1, 1);
    interrupt_unlock();

    if ((source & FULL_WAKE) && (p33_read(P3_LVCMP_CON) & DETECT)) {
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
            charger_update(P3_CHG_WKUP, 1, 1, 1);
            charger_update(P3_CHG_WKUP, 0, 1, 1);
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
