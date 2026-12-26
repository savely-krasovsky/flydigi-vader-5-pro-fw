#include "driver/spi.h"
#include "driver/spi_regs.h"
#include "system/fault.h"

Spi *const spi_ports[SPI_COUNT] = {SPI0, SPI1, SPI2};

void spi_interrupt(int device, bool enabled)
{
    Spi *spi = spi_ports[spi_index(device)];
    if (enabled)
        spi->control |= SPI_INTERRUPT_ENABLE;
    else
        spi->control &= ~SPI_INTERRUPT_ENABLE;
}

void spi_disable(int device)
{
    spi_ports[spi_index(device)]->control &= ~SPI_ENABLE;
}

void spi_enable(int device)
{
    spi_ports[spi_index(device)]->control |= SPI_ENABLE;
}

void spi_dma(int device, void *buffer, unsigned count, SpiDirection direction)
{
    unsigned index = spi_index(device);
    /* The SPI DMA address must start on a word boundary. */
    if ((uintptr_t)buffer & (sizeof(uint32_t) - 1)) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    Spi *spi = spi_ports[index];
    if (direction == SPI_TRANSMIT)
        spi->control &= ~SPI_READ;
    else
        spi->control |= SPI_READ;
    spi->address = (uintptr_t)buffer;
    spi->count = count;
}

bool spi_pending(int device)
{
    return spi_ports[spi_index(device)]->control & SPI_PENDING;
}

void spi_ack(int device)
{
    spi_ports[spi_index(device)]->control |= SPI_CLEAR;
}

void spi_full_duplex(int device)
{
    Spi *spi = spi_ports[spi_index(device)];
    spi->control |= SPI_BIDIRECTIONAL;
    spi->control &= ~SPI_WIDTH_MASK;
}
