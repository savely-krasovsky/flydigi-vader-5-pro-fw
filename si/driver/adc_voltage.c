#include "driver/adc_voltage.h"
#include "driver/adc.h"
#include "driver/adc_conversion.h"
#include "driver/boot.h"
#include "kernel/arithmetic.h"

/* The eFuse holds the error of the reference as a sign and five bits above
 * the trim of the battery. */
enum { TRIM_SHIFT = 4, TRIM_STEPS = 31, TRIM_NEGATIVE = 32 };

static const double NOMINAL_MV = 1168.0;
static const double TRIM_STEP_MV = 3.2;

/* The PMU passes a quarter of the battery voltage. */
enum { BATTERY_RATIO = 4 };

unsigned adc_bandgap_mv(void)
{
    unsigned trim = boot_state()->trim >> TRIM_SHIFT;
    double correction = (trim & TRIM_STEPS) * TRIM_STEP_MV;
    return (unsigned)(NOMINAL_MV + (trim & TRIM_NEGATIVE ? -correction : correction));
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
    return adc_measure_mv(battery, reference) * BATTERY_RATIO;
}
