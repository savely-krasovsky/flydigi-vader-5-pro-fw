#ifndef SI_P33_H
#define SI_P33_H

#include <stdint.h>

enum { P3_WDT_CON = 0x80, P3_PR_PWR = 0xa0, P3_ANA_LAT = 0xaf, R3_PR_IN = 0x8098 };

uint8_t p33_read(uint16_t address);
void p33_write(uint16_t address, uint8_t value);
void p33_and(uint16_t address, uint8_t mask);
void p33_or(uint16_t address, uint8_t mask);
void p33_update(uint16_t address, unsigned shift, unsigned width, uint8_t value);
void p33_reset(void);

#endif
