#ifndef SI_CRC_H
#define SI_CRC_H

#include <stdint.h>

void crc_start(void);
uint16_t CRC16(const void *data, unsigned length);
uint16_t crc16(const void *data, unsigned length);

#endif
