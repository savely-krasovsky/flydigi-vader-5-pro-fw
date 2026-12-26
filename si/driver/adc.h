#ifndef SI_ADC_H
#define SI_ADC_H

#include <stddef.h>
#include <stdint.h>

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

uint16_t adc_sum(uint32_t channel);
unsigned adc_battery_mv(void);
void adc_start(void);
void adc_add(uint32_t channel);
/* Encoded audio requests must name an input of the seven-bit mux. */
uint16_t adc_sample(uint32_t channel);

#endif
