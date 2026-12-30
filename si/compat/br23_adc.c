/* Translate the Soundbox ADC entry points used by SI. */
#include "jieli_types.h"
#include "cpu/br23/power_state.h"
#include "driver/adc.h"
#include "driver/boot.h"
#include <asm/adc_api.h>
#include <asm/efuse.h>
#include <asm/power_interface.h>

/* The SDK declares get_vbg_trim() without a parameter list. */
u16 get_vbg_trim(void);

_Static_assert(ADC_MAX_CH == 8 && AD_CH_VBAT == 0x50000f && AD_CH_WVDD == 0x70000f,
               "BR23 ADC queue and mux encoding");

void adc_pmu_detect_en(u32 enable)
{
    p33_update(P3_ANA_CON4, 4, 1, 0);
    p33_update(P3_ANA_CON4, P33_FIELD(PMU_DETECT_ENABLE), enable);
}

void adc_pmu_ch_select(u32 input)
{
    p33_update(P3_ANA_CON4, P33_FIELD(PMU_ADC_INPUT), input);
}

u16 get_vbg_trim(void)
{
    return boot_state()->trim >> 4;
}

void power_set_wvdd(u8 level)
{
    power.weak_level = level;
}

void adc_add(uint32_t channel)
{
    adc_add_sample_ch(channel);
}

unsigned adc_next(int slot)
{
    return adc_get_next_ch(slot);
}

uint16_t adc_sum(uint32_t channel)
{
    return adc_get_value(channel);
}

unsigned adc_battery_mv(void)
{
    return adc_get_voltage(AD_CH_VBAT) * 4;
}
