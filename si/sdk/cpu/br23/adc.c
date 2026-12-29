#include "driver/adc.h"
#include "base/state.h"
#include "driver/boot.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/clock.h"
#include "driver/delay.h"
#include "driver/p33.h"
#include "cpu/br23/power_state.h"
#include "kernel/arithmetic.h"
#include "kernel/interrupt.h"
#include "kernel/timer.h"
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

enum { ADC_CHANNELS = 8, ADC_SAMPLES = 8 };

typedef struct {
    uint32_t channel;
    uint16_t sum;
    uint16_t reserved;
} AdcChannel;

_Static_assert(sizeof(AdcChannel) == 8 && offsetof(AdcChannel, sum) == 4, "ADC scan slot");

typedef struct {
    AdcChannel slots[ADC_CHANNELS], exclusive;
} AdcScan;

_Static_assert(sizeof(AdcScan) == 72 && offsetof(AdcScan, exclusive) == 64, "ADC scan table");

typedef struct {
    AdcScan scan;
    volatile uint16_t result;
    uint16_t samples[ADC_CHANNELS][ADC_SAMPLES];
    uint8_t slot;
    uint8_t weak_level;
} AdcState;

MODULE_STATE AdcState adc_state;

void adc_add(uint32_t channel)
{
    for (unsigned i = 0; i < ADC_CHANNELS; i++) {
        AdcChannel *slot = &adc_state.scan.slots[i];
        if (slot->channel == channel)
            return;
        if (slot->channel == UINT32_MAX) {
            slot->channel = channel;
            slot->sum = 1;
            return;
        }
    }
}

uint16_t adc_sum(uint32_t channel)
{
    for (int i = 0; i < ADC_CHANNELS; i++)
        if (adc_state.scan.slots[i].channel == channel)
            return adc_state.scan.slots[i].sum;
    return 0;
}

unsigned adc_next(int slot)
{
    for (++slot; slot < ADC_CHANNELS; ++slot)
        if (adc_state.scan.slots[slot].channel != UINT32_MAX)
            return slot;
    return 0;
}

enum {
    ADC_ENABLE = 1u << 4,
    ADC_CLEAR = 1u << 6,
    ADC_PENDING = 1u << 7,
    ADC_MUX = 15,
    ADC_BANDGAP = ADC_MUX,
    ADC_BATTERY = (5u << 20) | ADC_MUX,
    ADC_WEAK_SUPPLY = (7u << 20) | ADC_MUX
};

/* The gates of the analog blocks to the ADC, besides that of the PMU. */
enum {
    PLL_CONTROL1_ADC = 1u << 18,
    FM_MUX_ADC = 1u << 19,
    WIRELESS_ANALOG4_ADC = 1u << 6,
    AUDIO_MUX_SHIFT = 24
};

/* A mux request uses bits 16..19 for the block and 20..31 for its input. */
enum {
    MUX_SOURCE_MASK = 0xfffff,
    MUX_INPUT_SHIFT = 20,
    MUX_PMU = ADC_MUX,
    MUX_AUDIO = (1u << 16) | ADC_MUX,
    MUX_PLL = (2u << 16) | ADC_MUX,
    MUX_FM = (3u << 16) | ADC_MUX,
    MUX_RADIO = (4u << 16) | ADC_MUX,
};

/* The seven gates of the audio mux. Two of them are active high. */
enum {
    AUDIO_GATES = 0x7f,
    AUDIO_GATES_CLOSED = 0x73,
    AUDIO_GATE_HIGH_FIRST = 2,
    AUDIO_GATE_HIGH_LAST = 3
};

/* The clock and settling time of the converter, and ADC_CLEAR. */
enum { ADC_SETTING = 0xf06e, ADC_INPUT_SHIFT = 8, ADC_INPUT_MASK = 15 };

/* The IRQ still takes the upper halfword, as in Soundbox 0.0.6.
 * With the newer mux encoding this passes 0x70 and selects PMU input 0. */
enum { PMU_IDLE_SOURCE = ADC_WEAK_SUPPLY >> 16 };

/* Battery conversions between two reference samples on this board. */
enum { REFERENCE_INTERVAL = 20 };

static uint16_t reference_count = REFERENCE_INTERVAL;

static void adc_enable_pmu(void)
{
    p33_update(P3_ANA_CON4, 4, 1, 0);
    p33_update(P3_ANA_CON4, P33_FIELD(PMU_DETECT_ENABLE), 1);
}

static void adc_select_pmu(unsigned source)
{
    p33_update(P3_ANA_CON4, P33_FIELD(PMU_ADC_INPUT), source);
}

static void audio_mux(unsigned gates)
{
    ADC_AUDIO_MUX =
        (ADC_AUDIO_MUX & ~((unsigned)AUDIO_GATES << AUDIO_MUX_SHIFT)) | gates << AUDIO_MUX_SHIFT;
}

static void adc_mux(uint32_t channel)
{
    unsigned input = channel >> MUX_INPUT_SHIFT;
    p33_update(P3_ANA_CON4, P33_FIELD(PMU_DETECT_ENABLE), 0);
    audio_mux(AUDIO_GATES_CLOSED);
    PLL_CONTROL1 &= ~PLL_CONTROL1_ADC;
    ADC_FM_MUX &= ~FM_MUX_ADC;
    WIRELESS_ANALOG[4] &= ~WIRELESS_ANALOG4_ADC;

    switch (channel & MUX_SOURCE_MASK) {
        case MUX_PMU:
            adc_enable_pmu();
            adc_select_pmu(input);
            break;
        case MUX_AUDIO: {
            unsigned gate = 1u << input;
            bool high = input == AUDIO_GATE_HIGH_FIRST || input == AUDIO_GATE_HIGH_LAST;
            unsigned gates = high ? AUDIO_GATES_CLOSED | gate : AUDIO_GATES_CLOSED & ~gate;
            audio_mux(gates & AUDIO_GATES);
            break;
        }
        case MUX_PLL:
            PLL_CONTROL1 |= PLL_CONTROL1_ADC;
            PLL_CONTROL1 = (PLL_CONTROL1 & ~(3u << 16)) | (input & 3) << 16;
            break;
        case MUX_FM:
            ADC_FM_MUX |= FM_MUX_ADC;
            ADC_FM_MUX = (ADC_FM_MUX & ~(7u << 21)) | (input & 7) << 21;
            break;
        case MUX_RADIO:
            WIRELESS_ANALOG[4] |= WIRELESS_ANALOG4_ADC;
            break;
        default:
            break;
    }
}

uint32_t adc_sample(uint32_t channel)
{
    uint16_t previous = adc_state.result;
    adc_state.result = UINT16_MAX;
    uint32_t control = ADC_SETTING | (channel & ADC_INPUT_MASK) << ADC_INPUT_SHIFT;
    if ((uint16_t)channel == ADC_MUX)
        adc_mux(channel);
    ADC_CONTROL = control;
    ADC_CONTROL |= ADC_ENABLE;
    ADC_CONTROL |= ADC_CLEAR;
    return previous;
}

static INTERRUPT void adc_irq(void)
{
    adc_state.result = ADC_RESULT;
    adc_select_pmu(PMU_IDLE_SOURCE);
    interrupt_lock();
    ADC_CONTROL = ADC_CLEAR;
    ADC_CONTROL = 0;
    interrupt_unlock();
}

static __attribute__((section(".ram_code.adc"))) INTERRUPT void adc_timer_irq(void)
{
    TIMER3->control |= TIMER_CLEAR;
    if (adc_state.scan.exclusive.channel != UINT32_MAX || (ADC_CONTROL & ADC_ENABLE))
        return;

    uint8_t next = adc_next(adc_state.slot);
    if (adc_state.scan.slots[next].channel == ADC_BANDGAP) {
        if (++reference_count >= REFERENCE_INTERVAL)
            reference_count = 0;
        else
            next = adc_next(next);
    }

    unsigned result = adc_sample(adc_state.scan.slots[next].channel);
    unsigned slot = adc_state.slot;
    uint16_t *samples = adc_state.samples[slot];
    unsigned sum = 0;
    unsigned i;
    for (i = 0; i < ADC_SAMPLES - 1; i++) {
        samples[i] = samples[i + 1];
        sum += samples[i];
    }
    samples[i] = result;
    adc_state.scan.slots[slot].sum = sum + result;
    adc_state.slot = next;
}

/* The eFuse holds the error of the reference as a sign and five bits above
 * the trim of the battery. */
enum { TRIM_SHIFT = 4, TRIM_STEPS = 31, TRIM_NEGATIVE = 32 };

static const double NOMINAL_MV = 1168.0;
static const double TRIM_STEP_MV = 3.2;

/* The PMU passes a quarter of the battery voltage. */
enum { BATTERY_RATIO = 4 };

static unsigned adc_bandgap_mv(void)
{
    unsigned trim = boot_state()->trim >> TRIM_SHIFT;
    double correction = (trim & TRIM_STEPS) * TRIM_STEP_MV;
    return (unsigned)(NOMINAL_MV + (trim & TRIM_NEGATIVE ? -correction : correction));
}

/* The reference channel can read zero before the first scan. Either
 * measurement path then reports zero. */
static unsigned adc_measure_mv(unsigned measured, unsigned reference)
{
    return divide(adc_bandgap_mv() * measured, reference);
}

unsigned adc_battery_mv(void)
{
    unsigned reference = adc_sum(ADC_BANDGAP);
    unsigned battery = adc_sum(ADC_BATTERY);
    return adc_measure_mv(battery, reference) * BATTERY_RATIO;
}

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
    return adc_measure_mv(supply_sum / TRIM_SAMPLES, bandgap_sum / TRIM_SAMPLES);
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

    int bus = clk_get("lsb");
    interrupt_register(IRQ_TIMER3, 3, adc_timer_irq);
    TIMER3->count = 0;
    TIMER3->period = bus / (SCAN_PRESCALE * SCAN_HZ);
    TIMER3->control = TIMER_COUNT | SCAN_PRESCALE_CODE << TIMER_PRESCALE_SHIFT;
}
