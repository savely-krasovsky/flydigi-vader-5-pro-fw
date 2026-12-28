#ifndef SI_ADC_CONVERSION_H
#define SI_ADC_CONVERSION_H

#include "kernel/interrupt.h"

enum {
    ADC_ENABLE = 1u << 4,
    ADC_CLEAR = 1u << 6,
    ADC_PENDING = 1u << 7,
    ADC_MUX = 15,
    ADC_BANDGAP = ADC_MUX,
    ADC_BATTERY = (5u << 20) | ADC_MUX,
    ADC_WEAK_SUPPLY = (7u << 20) | ADC_MUX
};

unsigned adc_next(int slot);
void adc_enable_pmu(void);
INTERRUPT void adc_irq(void);
INTERRUPT void adc_timer_irq(void);

#endif
