#ifndef SI_CLOCK_SWITCH_H
#define SI_CLOCK_SWITCH_H

void clock_set(const char *name, unsigned hz);

void pll_apply_dividers(void);

#endif
