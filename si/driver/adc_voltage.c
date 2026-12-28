#include "driver/adc_voltage.h"
#include "driver/adc.h"
#include "driver/adc_conversion.h"
#include "driver/boot.h"
#include "kernel/arithmetic.h"

unsigned adc_bandgap_mv(void)
{
    unsigned trim = boot_state()->trim >> 4;
    double correction = (trim & 31) * 3.2;
    return 1168.0 + (trim & 32 ? -correction : correction);
}

/* The reference channel can read zero before the first scan. Either
 * measurement path then reports zero. */
static unsigned adc_measure_mv(unsigned measured, unsigned reference)
{
    return divide(adc_bandgap_mv() * measured, reference);
}

unsigned adc_battery_mv(void)
{
    unsigned reference = adc_sum(ADC_BANDGAP);
    unsigned battery = adc_sum(ADC_BATTERY);
    return adc_measure_mv(battery, reference) * 4;
}
