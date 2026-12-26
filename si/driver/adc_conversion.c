#include "driver/adc_conversion.h"
#include "driver/adc.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"

/* A mux request uses bits 16..19 for the block and 20..31 for its input. */
enum {
    MUX_SOURCE_MASK = 0xfffff,
    MUX_PMU = ADC_MUX,
    MUX_AUDIO = (1u << 16) | ADC_MUX,
    MUX_PLL = (2u << 16) | ADC_MUX,
    MUX_FM = (3u << 16) | ADC_MUX,
    MUX_RADIO = (4u << 16) | ADC_MUX,
    REFERENCE_INTERVAL = 20
};

static uint16_t reference_count = REFERENCE_INTERVAL;

unsigned adc_next(int slot)
{
    for (++slot; slot < ADC_CHANNELS; ++slot)
        if (controller.adc_scan.slots[slot].channel != UINT32_MAX)
            return slot;
    return 0;
}

void adc_enable_pmu(void)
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

    switch (channel & MUX_SOURCE_MASK) {
        case MUX_PMU:
            adc_enable_pmu();
            adc_select_pmu(channel >> 20);
            break;
        case MUX_AUDIO: {
            unsigned input = channel >> 20;
            /* The audio inputs select individual bits of the seven-bit mux. */
            unsigned mask = 1u << input;
            unsigned pins = input == 2 || input == 3 ? 0x73 | mask : 0x73 & ~mask;
            ADC_AUDIO_MUX = (ADC_AUDIO_MUX & ~(127u << 24)) | ((pins & 127) << 24);
            break;
        }
        case MUX_PLL:
            PLL_CONTROL1 |= 1u << 18;
            PLL_CONTROL1 = (PLL_CONTROL1 & ~(3u << 16)) | ((channel >> 20) & 3) << 16;
            break;
        case MUX_FM:
            ADC_FM_MUX |= 1u << 19;
            ADC_FM_MUX = (ADC_FM_MUX & ~(7u << 21)) | ((channel >> 20) & 7) << 21;
            break;
        case MUX_RADIO:
            WIRELESS_ANALOG[4] |= 1u << 6;
            break;
    }
}

/* A conversion starts while the caller consumes the preceding result. */
uint16_t adc_sample(uint32_t channel)
{
    uint16_t previous = controller.adc_result;
    controller.adc_result = UINT16_MAX;
    uint32_t control = 0xf06e | (channel & 15) << 8;
    if ((uint16_t)channel == ADC_MUX)
        adc_mux(channel);
    ADC_CONTROL = control;
    ADC_CONTROL |= ADC_ENABLE;
    ADC_CONTROL |= ADC_CLEAR;
    return previous;
}

INTERRUPT void adc_irq(void)
{
    controller.adc_result = ADC_RESULT;
    adc_select_pmu(0x70);
    interrupt_lock();
    ADC_CONTROL = ADC_CLEAR;
    ADC_CONTROL = 0;
    interrupt_unlock();
}

/* Timer 3 enters through RAM. Keep its own linker input outside the
 * contiguous conversion code in flash (see ramcode.ld). */
__attribute__((section(".text.adc_timer_irq"))) INTERRUPT void adc_timer_irq(void)
{
    TIMER3->control |= 1u << 14;
    if (controller.adc_scan.exclusive.channel != UINT32_MAX || (ADC_CONTROL & ADC_ENABLE))
        return;

    uint8_t next = adc_next(controller.adc_slot);
    if (controller.adc_scan.slots[next].channel == ADC_BANDGAP) {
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
