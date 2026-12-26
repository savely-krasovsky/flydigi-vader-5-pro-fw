#ifndef SI_BLUETOOTH_BYTES_H
#define SI_BLUETOOTH_BYTES_H

#include <stdint.h>

/* The controller SDK calls this entry point by name. */
void endian_change(uint8_t *data, uint16_t length);

#endif
