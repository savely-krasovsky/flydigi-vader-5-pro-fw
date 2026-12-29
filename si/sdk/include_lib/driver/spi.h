#ifndef SI_SPI_H
#define SI_SPI_H

#include "driver/cpu/br23/asm/spi.h"
#include <stdbool.h>
#include <stdint.h>

enum { SPI_BUS0, SPI_BUS1, SPI_BUS2, SPI_COUNT };
enum { SPI_TRANSMIT, SPI_RECEIVE };

enum { SPI_NO_ROLE = UINT8_MAX };

/* A board can reserve the input and clock pads of a group for GPIO.
 * Zero leaves all signals connected. */
extern const uint8_t spi_output_only_group[SPI_COUNT];

void spi_disable(int device);
void spi_enable(int device);

#endif
