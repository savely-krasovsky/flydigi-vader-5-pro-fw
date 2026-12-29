#ifndef SI_NOR_BUS_H
#define SI_NOR_BUS_H

#include <stdint.h>

void nor_enter(void);
void nor_leave(uint8_t active);
void nor_delay(unsigned us);

#endif
