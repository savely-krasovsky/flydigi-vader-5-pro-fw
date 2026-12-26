#ifndef SI_P33_H
#define SI_P33_H

#include <stdint.h>

enum {
    P3_ANA_CON0 = 0,
    P3_ANA_CON1 = 1,
    P3_ANA_CON2 = 2,
    P3_ANA_CON4 = 4,
    P3_ANA_CON5 = 5,
    P3_ANA_CON6 = 6,
    P3_ANA_CON7 = 7,
    P3_ANA_CON9 = 9,
    P3_L5V_CON0 = 0x0c,
    P3_FSPG_CON = 0x0f,
    P3_VLVD_CON = 0x11,
    P3_RST_SRC = 0x12,
    P3_LRC_CON0 = 0x13,
    P3_LRC_CON1 = 0x14,
    P3_ANA_KEEP = 0x16,
    P3_VLD_KEEP = 0x17,
    P3_CHG_WKUP = 0x18,
    P3_CHG_CON0 = 0x1a,
    P3_CHG_CON1 = 0x1b,
    P3_CHG_CON2 = 0x1c,
    P3_PMU_CON0 = 0x30,
    P3_PMU_CON1 = 0x31,
    P3_PMU_CON2 = 0x32,
    P3_PMU_CON4 = 0x34,
    P3_PMU_CON5 = 0x35,
    P3_LP_PRP0 = 0x36,
    P3_LP_PRP1 = 0x37,
    P3_LP_STB0_STB1 = 0x38,
    P3_LP_STB2_STB3 = 0x39,
    P3_LP_STB4_STB5 = 0x3a,
    P3_LP_STB6 = 0x3b,
    P3_LP_RSC00 = 0x40,
    P3_LP_PRD00 = 0x44,
    P3_LP_RSC10 = 0x48,
    P3_LP_PRD10 = 0x4c,
    P3_LP_TMR0_CLK = 0x54,
    P3_LP_TMR0_CON = 0x58,
    P3_LP_TMR1_CON = 0x59,
    P3_LP_CNTRD0 = 0x60,
    P3_IVS_SET = 0x72,
    P3_IVS_CLR = 0x73,
    P3_WLDO12_AUTO = 0x74,
    P3_WLDO06_AUTO = 0x75,
    P3_WDT_CON = 0x80,
    P3_WKUP_EN = 0x90,
    P3_WKUP_EDGE = 0x91,
    P3_WKUP_CPND = 0x92,
    P3_WKUP_PND = 0x93,
    P3_PINR_CON = 0x94,
    P3_WKUP_FLEN = 0x95,
    P3_PR_PWR = 0xa0,
    P3_LDO5V_CON = 0xa1,
    P3_LVCMP_CON = 0xa2,
    P3_L5DEM_CON = 0xa3,
    P3_OSL_CON = 0xa5,
    P3_WKUP_SRC = 0xa8,
    P3_WKUP_SUB = 0xa9,
    P3_PORT_FLT = 0xaa,
    P3_ANA_LAT = 0xaf,
    P3_EFUSE_CON0 = 0xb0,
    P3_EFUSE_CON1 = 0xb1,
    P3_EFUSE_RDAT = 0xb2,
    P3_PORT_SEL10 = 0xc0,
    P3_PORT_SEL11 = 0xc1,
    P3_PORT_SEL12 = 0xc2,
    P3_PORT_SEL13 = 0xc3,
    P3_PORT_SEL14 = 0xc4,
    P3_PORT_SEL15 = 0xc5,
    P3_PORT_SEL16 = 0xc6,
    P3_PORT_SEL17 = 0xc7,
    R3_ALM_CON = 0x8080,
    R3_PR_IN = 0x8098,
    R3_PR_OUT = 0x8099,
    R3_PR_DIR = 0x809a,
    R3_PR_DIE = 0x809b,
    R3_PR_PU = 0x809c,
    R3_PR_PD = 0x809d,
    R3_TIME_CPND = 0x80a1,
    R3_WKUP_SRC = 0x80a8,
    R3_RST_CON = 0x80ab
};

uint8_t p33_read(uint16_t address);
void p33_write(uint16_t address, uint8_t value);
void p33_and(uint16_t address, uint8_t mask);
void p33_or(uint16_t address, uint8_t mask);
void p33_update(uint16_t address, unsigned shift, unsigned width, uint8_t value);
void p33_reset(void);

uint32_t p33_read_period(uint8_t address);
uint32_t p33_read_counter(uint8_t select);
void p33_set_delays(const uint8_t delays[7]);
void p33_program_timer(uint8_t address, uint32_t wake, uint32_t period);

#endif
