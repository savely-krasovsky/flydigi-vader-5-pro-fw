#ifndef SI_SPI_H
#define SI_SPI_H

#include <stdbool.h>
#include <stdint.h>

enum { SPI_FLASH, SPI_MAIN, SPI_LEDS, SPI_COUNT };
typedef enum { SPI_TRANSMIT, SPI_RECEIVE } SpiDirection;

uint8_t spi_index(int device);
int spi_open(int device);
void spi_full_duplex(int device);
int spi_set_rate(int device, unsigned hz);
void spi_interrupt(int device, bool enabled);
void spi_disable(int device);
void spi_enable(int device);
void spi_write_byte(int device, uint8_t value);
void spi_dma(int device, void *buffer, unsigned count, SpiDirection direction);
bool spi_pending(int device);
void spi_ack(int device);

#endif
