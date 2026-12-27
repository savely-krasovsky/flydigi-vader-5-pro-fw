#include "driver/adc.h"
#include "reconstruction/ram.h"

void adc_add(uint32_t channel)
{
    for (unsigned i = 0; i < ADC_CHANNELS; i++) {
        AdcChannel *slot = &controller.adc_scan.slots[i];
        if (slot->channel == channel)
            return;
        if (slot->channel == UINT32_MAX) {
            slot->channel = channel;
            slot->sum = 1;
            return;
        }
    }
}

uint16_t adc_sum(uint32_t channel)
{
    for (int i = 0; i < ADC_CHANNELS; i++)
        if (controller.adc_scan.slots[i].channel == channel)
            return controller.adc_scan.slots[i].sum;
    return 0;
}
