#include "driver/charger.h"
#include "driver/p33.h"
#include "driver/regulator.h"
#include "driver/wakeup.h"
#include "reconstruction/ram.h"
#include "system/event.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"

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

void charger_notify(ChargeEvent code)
{
    SystemEvent event;
    event.type = EVENT_DEVICE;
    event.source = SOURCE_CHARGER;
    event.device.code = code;
    event.device.value = 0;
    event_post(&event);
}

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
    controller.input_power = 1;
    controller.charge_active = 1;
    controller.charger_online = 1;
    controller.input_samples = 0;
    timer_high_cancel(controller.input_timer);
    controller.input_timer = 0;
    if (controller.input_state & PRESENT)
        return;
    controller.input_state = PRESENT;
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
    controller.charger_online = 0;
    controller.off_samples = 0;
    timer_high_cancel(controller.input_timer);
    controller.input_timer = 0;
    if (controller.input_state & ABSENT)
        return;
    controller.input_state = ABSENT;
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
    controller.charger_online = 1;
    controller.input_power = 0;
    controller.charge_active = 0;
    controller.keep_samples = 0;
    timer_high_cancel(controller.input_timer);
    controller.input_timer = 0;
    if (controller.input_state & KEEP)
        return;
    controller.input_state = KEEP;
    p33_update(P3_LVCMP_CON, 1, 1, 0);
    p33_update(P3_LDO5V_CON, 1, 1, 1);
    wake_enable(7);
    if (controller.charger->off_filter)
        charger_notify(CHARGE_KEEP);
}

void charger_sample_input(void *argument)
{
    (void)argument;
    if (p33_read(P3_LVCMP_CON) & DETECT) {
        controller.off_samples = 0;
        controller.keep_samples = 0;
        if (controller.input_samples < INPUT_SAMPLES)
            controller.input_samples++;
        else
            input_present();
    } else if (!(p33_read(P3_LDO5V_CON) & DETECT)) {
        controller.input_power = 0;
        controller.charge_active = 0;
        controller.keep_samples = controller.input_samples = 0;
        if (controller.off_samples < controller.charger->off_filter + OFF_SAMPLES)
            controller.off_samples++;
        else
            input_absent();
    } else {
        /* The supply is present but below the battery comparator. */
        controller.input_samples = 0;
        controller.off_samples = 0;
        if (controller.keep_samples < INPUT_SAMPLES)
            controller.keep_samples++;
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
        controller.full_retry = 0;
        if (controller.full_samples < FULL_SAMPLES) {
            controller.full_samples++;
        } else {
            controller.full_samples = 0;
            timer_high_cancel(controller.full_timer);
            controller.full_timer = 0;
            charger_notify(CHARGE_FULL);
        }
    } else {
        controller.full_samples = 0;
        if (controller.full_retry) {
            controller.full_retry = 0;
            timer_high_cancel(controller.full_timer);
            controller.full_timer = 0;
            charger_update(P3_CHG_WKUP, 1, 1, 1);
            charger_update(P3_CHG_WKUP, 0, 1, 1);
        } else {
            controller.full_retry = 1;
        }
    }
}
