#ifndef SI_PLL_H
#define SI_PLL_H

#include <stdint.h>

void pll_voltage(void);
void pll_select(void);
void pll_outputs_enable(void);
void sfc_set_rate(uint8_t divider);
void pll_apply_dividers(void);
void pll_start(void);

#endif
