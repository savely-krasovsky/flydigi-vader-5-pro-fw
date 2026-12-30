#ifndef SI_BR23_ADC_API_H
#define SI_BR23_ADC_API_H

#include <stdint.h>

enum {
    ADC_MAX_CH = 8,
    AD_CH_MUX = 15,
    AD_CH_LDOREF = AD_CH_MUX,
    AD_CH_VBAT = (5u << 20) | AD_CH_MUX,
    AD_CH_WVDD = (7u << 20) | AD_CH_MUX,
};

void adc_init(void);
void adc_pmu_detect_en(uint32_t enable);
void adc_pmu_ch_select(uint32_t input);

/* Return the slot, or ADC_MAX_CH when the scan queue is full. */
uint32_t adc_add_sample_ch(uint32_t channel);
uint32_t adc_get_value(uint32_t channel);
uint32_t adc_get_voltage(uint32_t channel);

/* Start a conversion and return the preceding result. An audio request must
 * select one of the seven inputs of the audio mux. */
uint32_t adc_sample(uint32_t channel);

#endif
