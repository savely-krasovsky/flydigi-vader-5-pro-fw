#ifndef SI_ADC_H
#define SI_ADC_H

#include <stdint.h>

void adc_start(void);
unsigned adc_battery_mv(void);

void adc_add(uint32_t channel);
unsigned adc_next(int slot);
uint16_t adc_sum(uint32_t channel);

/* Start a conversion and return the preceding result. An audio request must
 * select one of the seven inputs of the audio mux. */
uint32_t adc_sample(uint32_t channel);

#endif
