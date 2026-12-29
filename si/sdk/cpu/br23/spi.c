#include "driver/spi.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "cpu/br23/spi_pins.h"
#include "driver/spi_regs.h"
#include "cpu/br23/usb_pad.h"
#include "kernel/fault.h"

static void configure_pins(unsigned index, uint8_t group, uint8_t role, uint8_t mode)
{
    if (mode == SPI_MODE_BIDIR_1BIT) {
        Spi *spi = spi_ports[index];
        spi->control |= SPI_BIDIRECTIONAL;
        spi->control &= ~SPI_WIDTH_MASK;
    }
    uint8_t route = group - 'A';
    const SpiPins *pins = &spi_routes[index].group[route];
    if (spi_output_only_group[index] == group) {
        spi_pin(pins->output, PIN_OUTPUT);
        return;
    }
    if (index == SPI_BUS2 && route == 1) {
        /* SPI2 group B routes clock and output through the USB pads. */
        enum { GPIO_MODE = 1u << 11 };
        USB_IO |= GPIO_MODE;
        spi_pin(pins->input, PIN_INPUT);
        USB_PAD_SET(USB_DP, USB_PAD_INPUT, false);
        USB_PAD_SET(USB_DM, USB_PAD_INPUT, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL, true);
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL, true);
        return;
    }
    spi_pin(pins->clock, role == SPI_ROLE_MASTER ? PIN_OUTPUT : PIN_INPUT);
    spi_pin(pins->output, PIN_OUTPUT);
    if (mode == SPI_MODE_BIDIR_1BIT)
        spi_pin(pins->input, PIN_INPUT);
}

int spi_open(int device)
{
    uint8_t index = spi_index(device);
    /* Validate the board route before changing any pin assignment. */
    uint8_t group = spi_group(device);
    uint8_t role = spi_role(device);
    const struct spi_platform_data *config = spi_config[index];
    spi_mux[index](group);
    configure_pins(index, group, role, config->mode);

    /* The board handles chip select separately. */
    Spi *spi = spi_ports[index];
    spi->control &= ~SPI_AUTO_SELECT;
    if (role == SPI_ROLE_MASTER)
        spi->control &= ~SPI_SLAVE;
    else if (role == SPI_ROLE_SLAVE)
        spi->control |= SPI_SLAVE;
    spi->control &= ~SPI_SAMPLE_FALLING;
    spi->control |= SPI_UPDATE_FALLING;
    spi->control |= SPI_SELECT_IDLE_HIGH;
    spi->control &= ~SPI_CLOCK_IDLE_HIGH;
    spi->control |= SPI_CLEAR;
    int error = spi_set_rate(device, config->clk);
    if (!error)
        spi->control |= SPI_ENABLE;
    return error;
}

int spi_set_rate(int device, unsigned hz)
{
    enum { INVALID_RATE = -22 };
    unsigned index = spi_index(device);
    unsigned bus = clock_lookup("spi");
    if (bus < hz)
        return INVALID_RATE;
    spi_ports[index]->baud = bus / hz - 1;
    return 0;
}

Spi *const spi_ports[SPI_COUNT] = {SPI0, SPI1, SPI2};

void spi_interrupt(int device, uint8_t enabled)
{
    Spi *spi = spi_ports[spi_index(device)];
    uint32_t flags = spi->control;
    if (enabled)
        flags |= SPI_INTERRUPT_ENABLE;
    else
        flags &= ~SPI_INTERRUPT_ENABLE;
    spi->control = flags;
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

uint8_t spi_pending(int device)
{
    return (spi_ports[spi_index(device)]->control & SPI_PENDING) != 0;
}

void spi_ack(int device)
{
    spi_ports[spi_index(device)]->control |= SPI_CLEAR;
}
