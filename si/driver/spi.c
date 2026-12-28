#include "driver/spi.h"
#include "driver/br23.h"
#include "driver/clock_lookup.h"
#include "driver/spi_pins.h"
#include "driver/spi_regs.h"
#include "kernel/fault.h"

enum { SPI_FULL_DUPLEX, SPI_NO_MODE = UINT8_MAX };

/* SPI0 belongs to the flash controller. The two board links both use
 * single-bit full duplex, including the LED port with no input pin. */
static uint8_t line_mode(int device)
{
    uint8_t mode = SPI_NO_MODE;
    switch (spi_index(device)) {
        case SPI_MAIN:
            mode = SPI_FULL_DUPLEX;
            break;
        case SPI_LEDS:
            mode = SPI_FULL_DUPLEX;
            break;
    }
    return mode;
}

static unsigned initial_rate(int device)
{
    enum { MAIN_HZ = 6000000, LED_HZ = 8000000 };
    switch (spi_index(device)) {
        case SPI_MAIN:
            return MAIN_HZ;
        case SPI_LEDS:
            return LED_HZ;
        default:
            return UINT8_MAX;
    }
}

static void configure_pins(int device, uint8_t mode)
{
    unsigned index = spi_index(device);
    uint8_t group = spi_group(device);
    uint8_t role = spi_role(device);
    if (mode == SPI_FULL_DUPLEX) {
        Spi *spi = spi_ports[index];
        spi->control |= SPI_BIDIRECTIONAL;
        spi->control &= ~SPI_WIDTH_MASK;
    }
    uint8_t route = group - 'A';
    const SpiPins *pins = &spi_routes[index].group[route];
    if (index == SPI_LEDS && route == 1) {
        /* SPI2 group B routes clock and output through the USB pads. */
        enum {
            GPIO_MODE = 1 << 11,
            DP_INPUT = 1 << 2,
            DM_INPUT = 1 << 3,
            DP_DIGITAL = 1 << 9,
            DM_DIGITAL = 1 << 10
        };
        USB_IO |= GPIO_MODE;
        spi_pin(pins->input, PIN_INPUT);
        USB_IO &= ~DP_INPUT;
        USB_IO &= ~DM_INPUT;
        USB_IO |= DP_DIGITAL;
        USB_IO |= DM_DIGITAL;
        return;
    }
    spi_pin(pins->clock, role == SPI_MASTER_ROLE ? PIN_OUTPUT : PIN_INPUT);
    spi_pin(pins->output, PIN_OUTPUT);
    if (mode == SPI_FULL_DUPLEX)
        spi_pin(pins->input, PIN_INPUT);
}

int spi_open(int device)
{
    uint8_t index = spi_index(device);
    /* Validate the board route before changing any pin assignment. */
    (void)spi_group(device);
    uint8_t mode = line_mode(device);
    uint8_t role = spi_role(device);
    unsigned rate = initial_rate(device);
    spi_mux[index](device);
    configure_pins(device, mode);

    /* PC2 is a GPIO interrupt. Neither bus uses automatic chip select. */
    Spi *spi = spi_ports[index];
    spi->control &= ~SPI_AUTO_SELECT;
    if (role == SPI_MASTER_ROLE)
        spi->control &= ~SPI_SLAVE;
    else if (role == SPI_SLAVE_ROLE)
        spi->control |= SPI_SLAVE;
    spi->control &= ~SPI_SAMPLE_FALLING;
    spi->control |= SPI_UPDATE_FALLING;
    spi->control |= SPI_SELECT_IDLE_HIGH;
    spi->control &= ~SPI_CLOCK_IDLE_HIGH;
    spi->control |= SPI_CLEAR;
    int error = spi_set_rate(device, rate);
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
