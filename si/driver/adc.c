#include "driver/adc.h"
#include "driver/adc_conversion.h"
#include "driver/adc_voltage.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/timer.h"
#include <string.h>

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

static unsigned adc_average(uint32_t channel)
{
    enum { TRIM_SAMPLES = 10 };
    adc_sample(channel);
    unsigned sum = 0;
    for (unsigned i = 0; i < TRIM_SAMPLES; i++) {
        while (!(ADC_CONTROL & ADC_PENDING)) {
        }
        sum += ADC_RESULT;
        ADC_CONTROL |= ADC_CLEAR;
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
        unsigned reference = adc_average(ADC_BANDGAP);
        unsigned measured = adc_average(ADC_WEAK_SUPPLY);
        unsigned mv = adc_measure_mv(measured, reference);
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
    adc_add(ADC_BATTERY);
    adc_add(ADC_BANDGAP);
    adc_enable_pmu();
    adc_sample(ADC_BATTERY);
    controller.adc_result = 1;
    interrupt_register(IRQ_ADC, 0, adc_irq);
    timer_user_start();

    unsigned bus = clock_rate("lsb");
    interrupt_register(IRQ_TIMER3, 3, adc_timer_irq);
    TIMER3->count = 0;
    TIMER3->period = bus / 40000;
    TIMER3->control = 0x11;
}
