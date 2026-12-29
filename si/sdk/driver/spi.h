#ifndef SI_SPI_H
#define SI_SPI_H

#include "include_lib/driver/cpu/br23/asm/spi.h"
#include <stdbool.h>
#include <stdint.h>

enum { SPI_BUS0, SPI_BUS1, SPI_BUS2, SPI_COUNT };
typedef enum { SPI_TRANSMIT, SPI_RECEIVE } SpiDirection;

enum { SPI_NO_ROLE = UINT8_MAX };

/* A board can reserve the input and clock pads of a group for GPIO.
 * Zero leaves all signals connected. */
extern const uint8_t spi_output_only_group[SPI_COUNT];

int spi_set_rate(int device, unsigned hz);
void spi_interrupt(int device, uint8_t enabled);
void spi_disable(int device);
void spi_enable(int device);
void spi_dma(int device, void *buffer, unsigned count, SpiDirection direction);
uint8_t spi_pending(int device);
void spi_ack(int device);

#endif
