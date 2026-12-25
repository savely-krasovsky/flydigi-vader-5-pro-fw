#include "driver/spi.h"
#include "system/fault.h"
#include <stddef.h>

typedef struct {
    volatile uint32_t control, baud, data, address, count;
} Spi;

_Static_assert(offsetof(Spi, address) == 12 && offsetof(Spi, count) == 16, "BR23 SPI DMA");

enum {
    ENABLE = 1u << 0,
    READ = 1u << 12,
    INTERRUPT_ENABLE = 1u << 13,
    CLEAR = 1u << 14,
    PENDING = 1u << 15
};

static Spi *const spi_ports[SPI_COUNT] = {(Spi *)0x1e1c00, (Spi *)0x1e1d00, (Spi *)0x1e1e00};

static uint8_t spi_index(int device)
{
    if (device >= SPI_COUNT) {
        fault_stop();
        for (;;) {
        }
    }
    return device;
}

void spi_interrupt(int device, bool enabled)
{
    Spi *spi = spi_ports[spi_index(device)];
    if (enabled)
        spi->control |= INTERRUPT_ENABLE;
    else
        spi->control &= ~INTERRUPT_ENABLE;
}

void spi_disable(int device)
{
    spi_ports[spi_index(device)]->control &= ~ENABLE;
}

void spi_enable(int device)
{
    spi_ports[spi_index(device)]->control |= ENABLE;
}

void spi_dma(int device, void *buffer, unsigned count, SpiDirection direction)
{
    unsigned index = spi_index(device);
    /* The SPI DMA address must start on a word boundary. */
    if ((uintptr_t)buffer & (sizeof(uint32_t) - 1)) {
        fault_stop();
        for (;;) {
        }
    }
    Spi *spi = spi_ports[index];
    if (direction != SPI_TRANSMIT)
        spi->control |= READ;
    else
        spi->control &= ~READ;
    spi->address = (uintptr_t)buffer;
    spi->count = count;
}

bool spi_pending(int device)
{
    return spi_ports[spi_index(device)]->control & PENDING;
}

void spi_ack(int device)
{
    spi_ports[spi_index(device)]->control |= CLEAR;
}
