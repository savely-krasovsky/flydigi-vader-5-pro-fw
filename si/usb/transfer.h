#ifndef SI_TRANSFER_H
#define SI_TRANSFER_H

#include <stdint.h>

void mass_read(uint32_t sector, uint16_t remaining);
void mass_write(uint32_t sector, uint16_t remaining);

#endif
