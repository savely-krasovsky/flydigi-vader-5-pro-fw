#include "driver/spi.h"
#include "driver/clock.h"
#include "driver/spi_pins.h"
#include "driver/spi_regs.h"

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
    uint8_t role = spi_role(device);
    spi_configure_pins(device);
    /* PC2 is a GPIO interrupt. Neither bus uses automatic chip select. */
    spi->control &= ~SPI_AUTO_SELECT;
    if (role == SPI_SLAVE_ROLE)
        spi->control |= SPI_SLAVE;
    else if (role == SPI_MASTER_ROLE)
        spi->control &= ~SPI_SLAVE;
    spi->control &= ~SPI_SAMPLE_FALLING;
    spi->control |= SPI_UPDATE_FALLING;
    spi->control |= SPI_SELECT_IDLE_HIGH;
    spi->control &= ~SPI_CLOCK_IDLE_HIGH;
    spi->control |= SPI_CLEAR;
    int error = spi_set_rate(device, role == SPI_SLAVE_ROLE ? MAIN_HZ : LED_HZ);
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
