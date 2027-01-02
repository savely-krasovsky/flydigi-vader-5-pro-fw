/* Check the IRQ declarations against the same SDK as the drivers. */
#include "base/jieli.h"
#include <stdbool.h>
#include <asm/hwi.h>
#include <asm/adc_api.h>
#include "kernel/interrupt.h"

_Static_assert(ADC_MAX_CH == 8 && AD_CH_VBAT == 0x50000f && AD_CH_WVDD == 0x70000f,
               "BR23 ADC queue and mux encoding");
