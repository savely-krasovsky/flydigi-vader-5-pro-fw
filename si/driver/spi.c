#include "driver/spi.h"
#include "driver/clock.h"
#include "driver/spi_pins.h"
#include "system/fault.h"
#include <stddef.h>

typedef struct {
    volatile uint32_t control, baud, data, address, count;
} Spi;

_Static_assert(offsetof(Spi, address) == 12 && offsetof(Spi, count) == 16, "BR23 SPI DMA");

enum {
    ENABLE = 1u << 0,
    SLAVE = 1u << 1,
    AUTO_SELECT = 1u << 2,
    BIDIRECTIONAL = 1u << 3,
    SAMPLE_FALLING = 1u << 4,
    UPDATE_FALLING = 1u << 5,
    CLOCK_IDLE_HIGH = 1u << 6,
    SELECT_IDLE_HIGH = 1u << 7,
    WIDTH_MASK = 3u << 10,
    READ = 1u << 12,
    INTERRUPT_ENABLE = 1u << 13,
    CLEAR = 1u << 14,
    PENDING = 1u << 15
};

static Spi *const spi_ports[SPI_COUNT] = {(Spi *)0x1e1c00, (Spi *)0x1e1d00, (Spi *)0x1e1e00};

uint8_t spi_index(int device)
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

static bool spi_slave(int device)
{
    return spi_index(device) == SPI_MAIN;
}

void spi_full_duplex(int device)
{
    Spi *spi = spi_ports[spi_index(device)];
    spi->control |= BIDIRECTIONAL;
    spi->control &= ~WIDTH_MASK;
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
    spi->control &= ~AUTO_SELECT;
    if (slave)
        spi->control |= SLAVE;
    else
        spi->control &= ~SLAVE;
    spi->control &= ~SAMPLE_FALLING;
    spi->control |= UPDATE_FALLING;
    spi->control |= SELECT_IDLE_HIGH;
    spi->control &= ~CLOCK_IDLE_HIGH;
    spi->control |= CLEAR;
    int error = spi_set_rate(device, slave ? MAIN_HZ : LED_HZ);
    if (!error)
        spi->control |= ENABLE;
    return error;
}

void spi_write_byte(int device, uint8_t value)
{
    enum { WAIT_LIMIT = (1u << 20) - 1 };
    Spi *spi = spi_ports[spi_index(device)];
    spi->control &= ~READ;
    spi->data = value;
    for (unsigned i = 0; i < WAIT_LIMIT; i++) {
        if (spi->control & PENDING) {
            spi->control |= CLEAR;
            break;
        }
    }
}
