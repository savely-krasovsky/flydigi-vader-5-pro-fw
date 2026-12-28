#ifndef SI_ADC_VOLTAGE_H
#define SI_ADC_VOLTAGE_H

/* The reference voltage of this chip, from its trim word. */
unsigned adc_bandgap_mv(void);
unsigned adc_battery_mv(void);

#endif
