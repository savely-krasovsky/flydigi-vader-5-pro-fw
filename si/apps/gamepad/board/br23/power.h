#ifndef SI_BOARD_POWER_H
#define SI_BOARD_POWER_H

#include "driver/power.h"

extern const PowerConfig board_power;

void board_power_setup(void);
void board_trigger_low(void);

#endif
