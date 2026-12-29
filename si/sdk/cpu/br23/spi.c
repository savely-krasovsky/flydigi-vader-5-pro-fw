#include "driver/spi.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/clock.h"
#include "cpu/br23/spi_pins.h"
#include "driver/spi_regs.h"
#include "cpu/br23/usb_pad.h"
#include "kernel/fault.h"
#include <errno.h>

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
        spi_io_port_init(pins->output, PIN_OUTPUT);
        return;
    }
    if (index == SPI_BUS2 && route == 1) {
        /* SPI2 group B routes clock and output through the USB pads. */
        enum { GPIO_MODE = 1u << 11 };
        USB_IO |= GPIO_MODE;
        spi_io_port_init(pins->input, PIN_INPUT);
        USB_PAD_SET(USB_DP, USB_PAD_INPUT, false);
        USB_PAD_SET(USB_DM, USB_PAD_INPUT, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL, true);
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL, true);
        return;
    }
    spi_io_port_init(pins->clock, role == SPI_ROLE_MASTER ? PIN_OUTPUT : PIN_INPUT);
    spi_io_port_init(pins->output, PIN_OUTPUT);
    if (mode == SPI_MODE_BIDIR_1BIT)
        spi_io_port_init(pins->input, PIN_INPUT);
}

int spi_open(spi_dev spi)
{
    uint8_t index = spi_get_info_id(spi);
    /* Validate the board route before changing any pin assignment. */
    uint8_t group = spi_get_info_port(spi);
    uint8_t role = spi_get_info_role(spi);
    const struct spi_platform_data *config = spi_config[index];
    spi_mux[index](group);
    configure_pins(index, group, role, config->mode);

    /* The board handles chip select separately. */
    Spi *regs = spi_ports[index];
    regs->control &= ~SPI_AUTO_SELECT;
    if (role == SPI_ROLE_MASTER)
        regs->control &= ~SPI_SLAVE;
    else if (role == SPI_ROLE_SLAVE)
        regs->control |= SPI_SLAVE;
    regs->control &= ~SPI_SAMPLE_FALLING;
    regs->control |= SPI_UPDATE_FALLING;
    regs->control |= SPI_SELECT_IDLE_HIGH;
    regs->control &= ~SPI_CLOCK_IDLE_HIGH;
    regs->control |= SPI_CLEAR;
    int error = spi_set_baud(spi, config->clk);
    if (!error)
        regs->control |= SPI_ENABLE;
    return error;
}

int spi_set_baud(spi_dev device, uint32_t hz)
{
    enum { INVALID_RATE = -22 };
    unsigned index = spi_get_info_id(device);
    unsigned bus = clk_get("spi");
    if (bus < hz)
        return INVALID_RATE;
    spi_ports[index]->baud = bus / hz - 1;
    return 0;
}

Spi *const spi_ports[SPI_COUNT] = {SPI0, SPI1, SPI2};

void spi_set_ie(spi_dev device, uint8_t enabled)
{
    Spi *spi = spi_ports[spi_get_info_id(device)];
    uint32_t flags = spi->control;
    if (enabled)
        flags |= SPI_INTERRUPT_ENABLE;
    else
        flags &= ~SPI_INTERRUPT_ENABLE;
    spi->control = flags;
}

void spi_disable(int device)
{
    spi_ports[spi_get_info_id(device)]->control &= ~SPI_ENABLE;
}

void spi_enable(int device)
{
    spi_ports[spi_get_info_id(device)]->control |= SPI_ENABLE;
}

int spi_send_byte(spi_dev spi, uint8_t byte)
{
    Spi *regs = spi_ports[spi_get_info_id(spi)];
    /* SI uses the same poll limit at every SPI clock rate. */
    unsigned remaining = (1u << 20) - 1;
    regs->control &= ~SPI_READ;
    regs->data = byte;
    while (!(regs->control & SPI_PENDING)) {
        if (!--remaining)
            return -EFAULT;
    }
    regs->control |= SPI_CLEAR;
    return 0;
}

void spi_dma_set_addr_for_isr(spi_dev device, void *buffer, uint32_t count, uint8_t direction)
{
    unsigned index = spi_get_info_id(device);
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

uint8_t spi_get_pending(spi_dev device)
{
    return (spi_ports[spi_get_info_id(device)]->control & SPI_PENDING) != 0;
}

void spi_clear_pending(spi_dev device)
{
    spi_ports[spi_get_info_id(device)]->control |= SPI_CLEAR;
}
