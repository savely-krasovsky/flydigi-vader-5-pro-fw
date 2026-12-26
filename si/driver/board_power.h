#ifndef SI_BOARD_POWER_H
#define SI_BOARD_POWER_H

#include <stdint.h>

void board_sleep_enter(unsigned stage);
void board_sleep_exit(uint32_t usec);

#endif
