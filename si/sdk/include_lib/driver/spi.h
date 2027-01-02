#ifndef SI_SPI_H
#define SI_SPI_H

#include "driver/cpu/br23/asm/spi.h"
#include <stdint.h>

enum { SPI_TRANSMIT, SPI_RECEIVE };

/* A board can reserve the input and clock pads of a group for GPIO.
 * Zero leaves all signals connected. */
extern const uint8_t spi_output_only_group[SPI_MAX_HW_NUM];

void spi_disable(int device);
void spi_enable(int device);

#endif
