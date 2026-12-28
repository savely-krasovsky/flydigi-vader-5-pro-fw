#ifndef SI_DRIVER_ADC_STATE_H
#define SI_DRIVER_ADC_STATE_H

#include "driver/adc.h"

typedef struct {
    AdcScan scan;
    volatile uint16_t result;
    uint16_t samples[ADC_CHANNELS][ADC_SAMPLES];
    uint8_t slot;
    uint8_t weak_level;
} AdcState;

extern AdcState adc_state;

#endif
