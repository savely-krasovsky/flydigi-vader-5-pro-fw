#ifndef SI_SPI_REGS_H
#define SI_SPI_REGS_H

#include "driver/spi.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    volatile uint32_t control, baud, data, address, count;
} Spi;

extern Spi *const spi_ports[SPI_COUNT];

_Static_assert(offsetof(Spi, address) == 12 && offsetof(Spi, count) == 16, "BR23 SPI DMA");

enum {
    SPI_ENABLE = 1u << 0,
    SPI_SLAVE = 1u << 1,
    SPI_AUTO_SELECT = 1u << 2,
    SPI_BIDIRECTIONAL = 1u << 3,
    SPI_SAMPLE_FALLING = 1u << 4,
    SPI_UPDATE_FALLING = 1u << 5,
    SPI_CLOCK_IDLE_HIGH = 1u << 6,
    SPI_SELECT_IDLE_HIGH = 1u << 7,
    SPI_WIDTH_MASK = 3u << 10,
    SPI_READ = 1u << 12,
    SPI_INTERRUPT_ENABLE = 1u << 13,
    SPI_CLEAR = 1u << 14,
    SPI_PENDING = 1u << 15
};

#define SPI0 ((Spi *)0x1e1c00)
#define SPI1 ((Spi *)0x1e1d00)
#define SPI2 ((Spi *)0x1e1e00)

/* Polled single-byte transfer used to prime the LED strip before DMA. */
static inline void spi_write_byte(Spi *spi, uint8_t value)
{
    unsigned remaining = (1u << 20) - 1;
    spi->control &= ~SPI_READ;
    spi->data = value;
    while (!(spi->control & SPI_PENDING)) {
        if (!--remaining)
            return;
    }
    spi->control |= SPI_CLEAR;
}

#endif
