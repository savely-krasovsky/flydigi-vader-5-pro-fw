#include "driver/adc.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "system/boot.h"
#include "system/interrupt.h"
#include "system/timer.h"
#include <string.h>

enum {
    ENABLE = 1u << 4,
    CLEAR = 1u << 6,
    PENDING = 1u << 7,
    INPUT_MUX = 15,
    PMU = 0,
    AUDIO = 1,
    PLL = 2,
    FM = 3,
    RADIO = 4,
    BANDGAP = INPUT_MUX,
    BATTERY = (5u << 20) | INPUT_MUX,
    WEAK_SUPPLY = (7u << 20) | INPUT_MUX,
    REFERENCE_INTERVAL = 20
};

static uint16_t reference_count = REFERENCE_INTERVAL;

static unsigned adc_next(int slot)
{
    for (++slot; slot < ADC_CHANNELS; ++slot)
        if (controller.adc_scan.slots[slot].channel != UINT32_MAX)
            return slot;
    return 0;
}

static void adc_enable_pmu(void)
{
    p33_update(P3_ANA_CON4, 4, 1, 0);
    p33_update(P3_ANA_CON4, 0, 1, 1);
}

static void adc_select_pmu(unsigned source)
{
    p33_update(P3_ANA_CON4, 1, 3, source);
}

static void adc_mux(uint32_t channel)
{
    p33_update(P3_ANA_CON4, 0, 1, 0);
    ADC_AUDIO_MUX = (ADC_AUDIO_MUX & ~(127u << 24)) | (0x73u << 24);
    PLL_CONTROL1 &= ~(1u << 18);
    ADC_FM_MUX &= ~(1u << 19);
    WIRELESS_ANALOG[4] &= ~(1u << 6);

    unsigned input = channel >> 20;
    switch ((channel >> 16) & 15) {
        case PMU:
            adc_enable_pmu();
            adc_select_pmu(input);
            break;
        case AUDIO: {
            unsigned mask = 1u << input;
            unsigned pins = input == 2 || input == 3 ? 0x73 | mask : 0x73 & ~mask;
            ADC_AUDIO_MUX = (ADC_AUDIO_MUX & ~(127u << 24)) | ((pins & 127) << 24);
            break;
        }
        case PLL:
            PLL_CONTROL1 |= 1u << 18;
            PLL_CONTROL1 = (PLL_CONTROL1 & ~(3u << 16)) | (input & 3) << 16;
            break;
        case FM:
            ADC_FM_MUX |= 1u << 19;
            ADC_FM_MUX = (ADC_FM_MUX & ~(7u << 21)) | (input & 7) << 21;
            break;
        case RADIO:
            WIRELESS_ANALOG[4] |= 1u << 6;
            break;
    }
}

/* A conversion starts while the caller consumes the preceding result. */
uint16_t adc_sample(uint32_t channel)
{
    uint16_t previous = controller.adc_result;
    controller.adc_result = UINT16_MAX;
    if ((uint16_t)channel == INPUT_MUX)
        adc_mux(channel);
    ADC_CONTROL = 0xf06e | (channel & 15) << 8;
    ADC_CONTROL |= ENABLE;
    ADC_CONTROL |= CLEAR;
    return previous;
}

static INTERRUPT void adc_irq(void)
{
    controller.adc_result = ADC_RESULT;
    adc_select_pmu(0x70);
    interrupt_lock();
    ADC_CONTROL = CLEAR;
    ADC_CONTROL = 0;
    interrupt_unlock();
}

void adc_add(uint32_t channel)
{
    for (unsigned i = 0; i < ADC_CHANNELS; i++) {
        AdcChannel *slot = &controller.adc_scan.slots[i];
        if (slot->channel == channel)
            return;
        if (slot->channel == UINT32_MAX) {
            slot->channel = channel;
            slot->sum = 1;
            return;
        }
    }
}

static INTERRUPT void adc_timer_irq(void)
{
    TIMER3->control |= 1u << 14;
    if (controller.adc_scan.exclusive.channel != UINT32_MAX || (ADC_CONTROL & ENABLE))
        return;

    unsigned next = adc_next(controller.adc_slot);
    if (controller.adc_scan.slots[next].channel == BANDGAP) {
        if (++reference_count >= REFERENCE_INTERVAL)
            reference_count = 0;
        else
            next = adc_next(next);
    }

    unsigned result = adc_sample(controller.adc_scan.slots[next].channel);
    unsigned slot = controller.adc_slot;
    uint16_t *samples = controller.adc_samples[slot];
    unsigned sum = 0;
    for (unsigned i = 1; i < ADC_SAMPLES; i++) {
        samples[i - 1] = samples[i];
        sum += samples[i];
    }
    samples[ADC_SAMPLES - 1] = result;
    controller.adc_scan.slots[slot].sum = sum + result;
    controller.adc_slot = next;
}

static unsigned adc_average(uint32_t channel)
{
    enum { TRIM_SAMPLES = 10 };
    adc_sample(channel);
    unsigned sum = 0;
    for (unsigned i = 0; i < TRIM_SAMPLES; i++) {
        while (!(ADC_CONTROL & PENDING)) {
        }
        sum += ADC_RESULT;
        ADC_CONTROL |= CLEAR;
    }
    return sum / TRIM_SAMPLES;
}

uint16_t adc_sum(uint32_t channel)
{
    for (int i = 0; i < ADC_CHANNELS; i++)
        if (controller.adc_scan.slots[i].channel == channel)
            return controller.adc_scan.slots[i].sum;
    return 0;
}

static unsigned bandgap_mv(void)
{
    unsigned trim = boot_info.trim >> 4;
    double correction = (trim & 31) * 3.2;
    return 1168.0 + (trim & 32 ? -correction : correction);
}

unsigned adc_battery_mv(void)
{
    unsigned reference = adc_sum(BANDGAP);
    unsigned battery = adc_sum(BATTERY);
    return reference ? (bandgap_mv() * battery / reference) * 4 : 0;
}

/* Step the weak regulator up until the measured voltage exceeds 700 mV.
 * The exhausted setting (8) is also passed to the sleep driver. */
static void calibrate_weak_supply(void)
{
    controller.weak_level = 0;
    p33_update(P3_WLDO06_AUTO, 0, 3, 0);
    p33_or(P3_ANA_CON1, 8);
    delay(2000);
    do {
        p33_update(P3_WLDO06_AUTO, 0, 3, controller.weak_level);
        delay(2000);
        adc_enable_pmu();
        unsigned reference = adc_average(BANDGAP);
        unsigned measured = adc_average(WEAK_SUPPLY);
        /* PI32v2 emulation yields zero when the reference is absent. */
        unsigned mv = reference ? bandgap_mv() * measured / reference : 0;
        if (mv > 700)
            break;
    } while (++controller.weak_level < 8);
    p33_and(P3_ANA_CON1, 0xf7);
    power.weak_level = controller.weak_level;
}

void adc_start(void)
{
    ADC_FM_MUX &= ~(1u << 19);
    WIRELESS_ANALOG[4] &= ~(1u << 6);
    ADC_AUDIO_MUX |= 1u << 24;
    ADC_AUDIO_MUX |= 1u << 25;
    ADC_AUDIO_MUX &= ~(1u << 26);
    ADC_AUDIO_MUX &= ~(1u << 27);
    ADC_AUDIO_MUX |= 1u << 28;
    ADC_AUDIO_MUX |= 1u << 29;
    ADC_AUDIO_MUX |= 1u << 30;
    PLL_CONTROL1 &= ~(1u << 18);
    calibrate_weak_supply();

    memset(&controller.adc_scan, 0xff, sizeof controller.adc_scan);
    memset(controller.adc_samples, 0, sizeof controller.adc_samples);
    ADC_CONTROL = 0;
    ADC_CONTROL = 0;
    adc_add(BATTERY);
    adc_add(BANDGAP);
    adc_enable_pmu();
    adc_sample(BATTERY);
    controller.adc_result = 1;
    interrupt_register(IRQ_ADC, 0, adc_irq);
    timer_user_start();

    unsigned bus = clock_rate("lsb");
    interrupt_register(IRQ_TIMER3, 3, adc_timer_irq);
    TIMER3->count = 0;
    TIMER3->period = bus / 40000;
    TIMER3->control = 0x11;
}
