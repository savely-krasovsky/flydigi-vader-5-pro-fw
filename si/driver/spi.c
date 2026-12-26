#include "driver/spi.h"
#include "driver/clock.h"
#include "driver/spi_pins.h"
#include "system/fault.h"
#include "driver/spi_regs.h"

static Spi *const spi_ports[SPI_COUNT] = {SPI0, SPI1, SPI2};

uint8_t spi_index(int device)
{
    if (device >= SPI_COUNT) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return device;
}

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
    if (direction != SPI_TRANSMIT)
        spi->control |= SPI_READ;
    else
        spi->control &= ~SPI_READ;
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

static bool spi_slave(int device)
{
    return spi_index(device) == SPI_MAIN;
}

void spi_full_duplex(int device)
{
    Spi *spi = spi_ports[spi_index(device)];
    spi->control |= SPI_BIDIRECTIONAL;
    spi->control &= ~SPI_WIDTH_MASK;
}

int spi_set_rate(int device, unsigned hz)
{
    enum { INVALID_RATE = -22 };
    unsigned index = spi_index(device);
    unsigned bus = clock_rate("spi");
    if (bus < hz)
        return INVALID_RATE;
    spi_ports[index]->baud = bus / hz - 1;
    return 0;
}

int spi_open(int device)
{
    enum { MAIN_HZ = 6000000, LED_HZ = 8000000 };
    Spi *spi = spi_ports[spi_index(device)];
    bool slave = spi_slave(device);
    spi_configure_pins(device, slave);
    /* PC2 is a GPIO interrupt. Neither bus uses automatic chip select. */
    spi->control &= ~SPI_AUTO_SELECT;
    if (slave)
        spi->control |= SPI_SLAVE;
    else
        spi->control &= ~SPI_SLAVE;
    spi->control &= ~SPI_SAMPLE_FALLING;
    spi->control |= SPI_UPDATE_FALLING;
    spi->control |= SPI_SELECT_IDLE_HIGH;
    spi->control &= ~SPI_CLOCK_IDLE_HIGH;
    spi->control |= SPI_CLEAR;
    int error = spi_set_rate(device, slave ? MAIN_HZ : LED_HZ);
    if (!error)
        spi->control |= SPI_ENABLE;
    return error;
}

void spi_write_byte(int device, uint8_t value)
{
    enum { WAIT_LIMIT = (1u << 20) - 1 };
    Spi *spi = spi_ports[spi_index(device)];
    spi->control &= ~SPI_READ;
    spi->data = value;
    for (unsigned i = 0; i < WAIT_LIMIT; i++) {
        if (spi->control & SPI_PENDING) {
            spi->control |= SPI_CLEAR;
            break;
        }
    }
}
