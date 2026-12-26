#ifndef SI_ADC_VOLTAGE_H
#define SI_ADC_VOLTAGE_H

#include "driver/adc.h"
#include "driver/adc_conversion.h"
#include "system/arithmetic.h"
#include "system/boot.h"

static inline unsigned adc_bandgap_mv(void)
{
    unsigned trim = boot_info.trim >> 4;
    double correction = (trim & 31) * 3.2;
    return 1168.0 + (trim & 32 ? -correction : correction);
}

/* The reference channel can read zero before the first scan. The BR23
 * divider then reports zero on either measurement path. */
static inline unsigned adc_measure_mv(unsigned measured, unsigned reference)
{
    uint32_t mv;
    PI32_DIVIDE(mv, adc_bandgap_mv() * measured, reference);
    return mv;
}

static inline unsigned adc_battery_mv(void)
{
    unsigned reference = adc_sum(ADC_BANDGAP);
    unsigned battery = adc_sum(ADC_BATTERY);
    return adc_measure_mv(battery, reference) * 4;
}

#endif
