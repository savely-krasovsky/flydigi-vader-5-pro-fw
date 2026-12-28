#ifndef SI_ADC_CONVERSION_H
#define SI_ADC_CONVERSION_H

#include "kernel/interrupt.h"
#include <stdint.h>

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

unsigned adc_next(int slot);
void adc_enable_pmu(void);
/* Encoded audio requests must name an input of the seven-bit mux. */
uint16_t adc_sample(uint32_t channel);
INTERRUPT void adc_irq(void);
INTERRUPT void adc_timer_irq(void);

#endif
