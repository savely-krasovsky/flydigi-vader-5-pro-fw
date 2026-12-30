#include "driver/p33.h"
#include "cpu/br23/p33_bus.h"
#include "driver/cpu/br23/asm/adc_api.h"

/* The PMU stays accessible while SFC is offline, so the whole bus runs
 * from RAM. */
#pragma code_seg(".volatile_ram_code")

enum { BUSY = 1u << 1, START = 1u << 4, READ_CLOCK = 0x5e };

uint8_t p33_buf(uint8_t value)
{
    P33->data = value;
    P33->control |= START;
    while (P33->control & BUSY) {
    }
    return P33->data;
}

void p33_and_1byte(uint16_t address, uint8_t mask)
{
    P33_BEGIN(address, P33_MASK);
    p33_buf(mask);
    P33_END();
}

void p33_or_1byte(uint16_t address, uint8_t mask)
{
    P33_BEGIN(address, P33_SET);
    p33_buf(mask);
    P33_END();
}

void p33_tx_1byte(uint16_t address, uint8_t value)
{
    P33_BEGIN(address, P33_WRITE);
    p33_buf(value);
    P33_END();
}

uint8_t p33_rx_1byte(uint16_t address)
{
    P33_BEGIN(address, P33_READ);
    uint8_t result = p33_buf(READ_CLOCK);
    P33_END();
    return result;
}

void P33_CON_SET(uint16_t address, uint8_t shift, uint8_t width, uint8_t value)
{
    unsigned bits = ~(~0u << width);
    uint8_t current = p33_rx_1byte(address);
    p33_tx_1byte(address, (current & ~(bits << shift)) | ((value & bits) << shift));
}

#pragma code_seg()

void adc_pmu_detect_en(uint32_t enable)
{
    P33_CON_SET(P3_ANA_CON4, 4, 1, 0);
    P33_CON_SET(P3_ANA_CON4, P33_FIELD(PMU_DETECT_ENABLE), enable);
}

void adc_pmu_ch_select(uint32_t input)
{
    P33_CON_SET(P3_ANA_CON4, P33_FIELD(PMU_ADC_INPUT), input);
}
