#include "driver/adc_conversion.h"
#include "driver/adc.h"
#include "driver/adc_state.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include <stdbool.h>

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

/* What adc_irq() passes as a source: its field takes the low three bits. */
enum { PMU_IDLE_SOURCE = 0x70 };

/* The scan takes the reference once in this many of its turns. */
enum { REFERENCE_INTERVAL = 20 };

static uint16_t reference_count = REFERENCE_INTERVAL;

unsigned adc_next(int slot)
{
    for (++slot; slot < ADC_CHANNELS; ++slot)
        if (adc_state.scan.slots[slot].channel != UINT32_MAX)
            return slot;
    return 0;
}

void adc_enable_pmu(void)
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

/* A conversion starts while the caller consumes the preceding result. */
uint16_t adc_sample(uint32_t channel)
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

INTERRUPT void adc_irq(void)
{
    adc_state.result = ADC_RESULT;
    adc_select_pmu(PMU_IDLE_SOURCE);
    interrupt_lock();
    ADC_CONTROL = ADC_CLEAR;
    ADC_CONTROL = 0;
    interrupt_unlock();
}

/* Timer 3 enters through RAM: ramcode.ld takes this section by its name. */
__attribute__((section(".text.adc_timer_irq"))) INTERRUPT void adc_timer_irq(void)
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
