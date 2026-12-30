#ifndef SI_SPI_REGS_H
#define SI_SPI_REGS_H

#include "driver/spi.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    volatile uint32_t control, baud, data, address, count;
} Spi;

_Static_assert(offsetof(Spi, address) == 12 && offsetof(Spi, count) == 16, "BR23 SPI DMA");

enum {
    SPI_ENABLE = 1u << 0,
    SPI_BIDIRECTIONAL = 1u << 3,
    SPI_WIDTH_MASK = 3u << 10,
    SPI_READ = 1u << 12,
    SPI_CLEAR = 1u << 14,
    SPI_PENDING = 1u << 15
};

#define SPI0 ((Spi *)0x1e1c00)
#define SPI1 ((Spi *)0x1e1d00)
#define SPI2 ((Spi *)0x1e1e00)

#endif
