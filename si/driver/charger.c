#include "driver/charger.h"
#include "driver/p33.h"
#include "driver/regulator.h"
#include "driver/wakeup.h"
#include "reconstruction/ram.h"
#include "system/event.h"
#include "system/interrupt.h"
#include "system/timer.h"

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

uint8_t charger_control = 3;

/* The charger keeps software copies of the settings. Reading the P33
 * registers back would also pick up live status bits. */
void charger_update(uint8_t address, unsigned shift, unsigned width, uint8_t value)
{
    uint8_t *setting;
    switch (address) {
        case P3_CHG_WKUP:
            setting = &controller.charger_wakeup;
            break;
        case P3_CHG_CON0:
            setting = &charger_control;
            break;
        case P3_CHG_CON1:
            setting = &controller.charger_control1;
            break;
        case P3_CHG_CON2:
            setting = &controller.charger_control2;
            break;
        default:
            return;
    }
    unsigned mask = (1u << width) - 1;
    *setting = (*setting & ~(mask << shift)) | ((value & mask) << shift);
    p33_write(address, *setting);
}

static void charger_notify(ChargeEvent code)
{
    SystemEvent event;
    event.type = EVENT_DEVICE;
    event.source = SOURCE_CHARGER;
    event.device.code = code;
    event.device.value = 0;
    event_post(&event);
}

static void stop_charging(void)
{
    charger_update(P3_CHG_CON0, 1, 1, 0);
    charger_update(P3_CHG_CON0, 0, 1, 0);
}

static void stop_input_poll(void)
{
    timer_high_cancel(controller.input_timer);
    controller.input_timer = 0;
}

static void input_present(void)
{
    controller.input_power = 1;
    controller.charge_active = 1;
    controller.charger_online = 1;
    controller.input_samples = 0;
    stop_input_poll();
    if (controller.input_state & PRESENT)
        return;
    controller.input_state = PRESENT;
    charger_notify(CHARGE_INPUT);
    stop_charging();
    charger_notify(CHARGE_START);
    p33_update(P3_LVCMP_CON, 1, 1, 1);
    p33_update(P3_LDO5V_CON, 1, 1, 1);
    wake_disable_charger();
}

static void input_absent(void)
{
    controller.charger_online = 0;
    controller.off_samples = 0;
    stop_input_poll();
    if (controller.input_state & ABSENT)
        return;
    controller.input_state = ABSENT;
    charger_update(P3_CHG_WKUP, 4, 1, 0);
    charger_update(P3_CHG_WKUP, 1, 1, 0);
    charger_update(P3_CHG_WKUP, 0, 1, 0);
    stop_charging();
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
    stop_input_poll();
    if (controller.input_state & KEEP)
        return;
    controller.input_state = KEEP;
    p33_update(P3_LVCMP_CON, 1, 1, 0);
    p33_update(P3_LDO5V_CON, 1, 1, 1);
    wake_enable(7);
    if (controller.charger->off_filter)
        charger_notify(CHARGE_KEEP);
}

static void charger_sample_input(void *argument)
{
    (void)argument;
    if (p33_read(P3_LVCMP_CON) & DETECT) {
        controller.off_samples = controller.keep_samples = 0;
        if (controller.input_samples < INPUT_SAMPLES)
            controller.input_samples++;
        else
            input_present();
    } else if (p33_read(P3_LDO5V_CON) & DETECT) {
        controller.input_samples = controller.off_samples = 0;
        if (controller.keep_samples < INPUT_SAMPLES)
            controller.keep_samples++;
        else
            input_keep();
    } else {
        controller.input_power = 0;
        controller.charge_active = 0;
        controller.keep_samples = controller.input_samples = 0;
        if (controller.off_samples < controller.charger->off_filter + OFF_SAMPLES)
            controller.off_samples++;
        else
            input_absent();
    }
}

static void stop_full_poll(void)
{
    timer_high_cancel(controller.full_timer);
    controller.full_timer = 0;
}

static void charger_sample_full(void *argument)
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
            stop_full_poll();
            charger_notify(CHARGE_FULL);
        }
    } else {
        controller.full_samples = 0;
        if (controller.full_retry) {
            controller.full_retry = 0;
            stop_full_poll();
            charger_update(P3_CHG_WKUP, 1, 1, 1);
            charger_update(P3_CHG_WKUP, 0, 1, 1);
        } else {
            controller.full_retry = 1;
        }
    }
}

void charger_input_wake(void)
{
    if (!controller.input_timer)
        controller.input_timer = timer_high_poll(charger_sample_input);
}

void charger_full_wake(void)
{
    if (!controller.full_timer)
        controller.full_timer = timer_high_poll(charger_sample_full);
}
