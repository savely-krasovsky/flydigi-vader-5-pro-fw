/* Check the IRQ and user timer declarations against the same SDK as the drivers. */
#include "jieli_types.h"
#include <stdbool.h>
#include <asm/hwi.h>
#include <asm/adc_api.h>
#include "kernel/interrupt.h"
#include <timer.h>
#undef SYS_HI_TIMER_ADD
#include "driver/p33.h"
#include "kernel/timer.h"
#include <asm/power/p33.h>

_Static_assert(ADC_MAX_CH == 8 && AD_CH_VBAT == 0x50000f && AD_CH_WVDD == 0x70000f,
               "BR23 ADC queue and mux encoding");

void P33_CON_SET(u16 address, u8 shift, u8 width, u8 value)
{
    p33_update(address, shift, width, value);
}
