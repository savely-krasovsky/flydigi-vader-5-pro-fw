#include "driver/adc_start.h"
#include "driver/adc.h"
#include "driver/adc_conversion.h"
#include "driver/adc_state.h"
#include "driver/adc_voltage.h"
#include "driver/br23.h"
#include "driver/clock_lookup.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "driver/power_state.h"
#include "kernel/arithmetic.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"
#include <string.h>

enum { TRIM_SAMPLES = 10 };

static unsigned sample_sum(uint32_t channel)
{
    unsigned sum = 0;
    adc_sample(channel);
    for (int i = 0; i < TRIM_SAMPLES; i++) {
        while (!(ADC_CONTROL & ADC_PENDING)) {
        }
        sum += ADC_RESULT;
        ADC_CONTROL |= ADC_CLEAR;
    }
    return sum;
}

static unsigned weak_supply_mv(void)
{
    adc_enable_pmu();
    unsigned bandgap_sum = sample_sum(ADC_BANDGAP);
    unsigned supply_sum = sample_sum(ADC_WEAK_SUPPLY);
    unsigned reference = bandgap_sum / TRIM_SAMPLES;
    unsigned mv = supply_sum / TRIM_SAMPLES;
    /* The bandgap reading can be zero during trim. The result is then zero and
     * the caller tries the next level. */
    return divide(mv * adc_bandgap_mv(), reference);
}

/* The weak regulator keeps the core alive in sleep. */
enum {
    WEAK_LEVEL = 7u << 0,
    WEAK_LEVELS = 8,
    WEAK_SUPPLY_MIN_MV = 700,
    WEAK_SUPPLY_SETTLE_LOOPS = 2000
};

/* Step the regulator up until it gives more than the minimum. If none does,
 * the sleep driver gets WEAK_LEVELS, which is past the last level. */
static void calibrate_weak_supply(void)
{
    adc_state.weak_level = 0;
    p33_update(P3_WLDO06_AUTO, P33_FIELD(WEAK_LEVEL), 0);
    p33_or(P3_ANA_CON1, WLDO06_ENABLE);
    delay(WEAK_SUPPLY_SETTLE_LOOPS);
    do {
        p33_update(P3_WLDO06_AUTO, P33_FIELD(WEAK_LEVEL), adc_state.weak_level);
        delay(WEAK_SUPPLY_SETTLE_LOOPS);
        unsigned mv = weak_supply_mv();
        if (mv > WEAK_SUPPLY_MIN_MV)
            break;
    } while (++adc_state.weak_level < WEAK_LEVELS);
    p33_and(P3_ANA_CON1, (uint8_t)~WLDO06_ENABLE);
    power.weak_level = adc_state.weak_level;
}

/* The scan takes one sample in each period of timer 3. */
enum { SCAN_HZ = 10000, SCAN_PRESCALE = 4, SCAN_PRESCALE_CODE = 1 };

/* Disconnect every block from the ADC. The gates 2 and 3 of the audio mux are
 * active high. */
static void close_analog_gates(void)
{
    ADC_FM_MUX &= ~FM_MUX_ADC;
    WIRELESS_ANALOG[4] &= ~WIRELESS_ANALOG4_ADC;
    ADC_AUDIO_MUX |= 1u << (AUDIO_MUX_SHIFT + 0);
    ADC_AUDIO_MUX |= 1u << (AUDIO_MUX_SHIFT + 1);
    ADC_AUDIO_MUX &= ~(1u << (AUDIO_MUX_SHIFT + 2));
    ADC_AUDIO_MUX &= ~(1u << (AUDIO_MUX_SHIFT + 3));
    ADC_AUDIO_MUX |= 1u << (AUDIO_MUX_SHIFT + 4);
    ADC_AUDIO_MUX |= 1u << (AUDIO_MUX_SHIFT + 5);
    ADC_AUDIO_MUX |= 1u << (AUDIO_MUX_SHIFT + 6);
    PLL_CONTROL1 &= ~PLL_CONTROL1_ADC;
}

void adc_start(void)
{
    close_analog_gates();
    calibrate_weak_supply();

    memset(&adc_state.scan, 0xff, sizeof adc_state.scan);
    memset(adc_state.samples, 0, sizeof adc_state.samples);
    ADC_CONTROL = 0;
    ADC_CONTROL = 0;
    adc_add(ADC_BATTERY);
    adc_add(ADC_BANDGAP);
    adc_enable_pmu();
    adc_sample(ADC_BATTERY);
    adc_state.result = 1;
    interrupt_register(IRQ_ADC, 0, adc_irq);
    timer_user_start();

    int bus = clock_lookup("lsb");
    interrupt_register(IRQ_TIMER3, 3, adc_timer_irq);
    TIMER3->count = 0;
    TIMER3->period = bus / (SCAN_PRESCALE * SCAN_HZ);
    TIMER3->control = TIMER_COUNT | SCAN_PRESCALE_CODE << TIMER_PRESCALE_SHIFT;
}
