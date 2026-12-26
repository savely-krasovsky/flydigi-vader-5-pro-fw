#include "driver/nor_spi.h"
#include "driver/br23.h"
#include "driver/spi_regs.h"

enum {
    SINGLE,
    FAST,
    DUAL_OUTPUT,
    QUAD_OUTPUT,
    DUAL_IO,
    QUAD_IO,
    DUAL_CONTINUOUS,
    QUAD_CONTINUOUS,
    DUAL_LINES = 1u << 10,
    QUAD_LINES = 2u << 10,
    CONTINUE = 0xa0
};

static unsigned read_mode(void)
{
    return (SFC->control >> 8) & 15;
}

void nor_select(bool high)
{
    enum { SELECT = 1u << 3 };
    GPIO_D->direction &= ~SELECT;
    uint32_t pins = GPIO_D->output;
    GPIO_D->output = high ? pins | SELECT : pins & ~SELECT;
}

static void nor_wait(void)
{
    __builtin_pi32v2_csync();
    while (!(SPI0->control & SPI_PENDING)) {
    }
    SPI0->control |= SPI_CLEAR;
}

void nor_send_byte(uint8_t value)
{
    SPI0->control |= SPI_BIDIRECTIONAL;
    SPI0->control &= ~SPI_READ;
    SPI0->data = value;
    nor_wait();
    SPI0->control &= ~SPI_BIDIRECTIONAL;
}

void nor_send_address(uint32_t offset)
{
    nor_send_byte(offset >> 16);
    nor_send_byte(offset >> 8);
    nor_send_byte(offset);
}

static uint8_t receive_lane_byte(void)
{
    SPI0->data = 0xff;
    nor_wait();
    return SPI0->data;
}

static void set_width(unsigned mode)
{
    switch (mode) {
        case DUAL_OUTPUT:
        case DUAL_IO:
        case DUAL_CONTINUOUS:
        case 8:
            SPI0->control |= DUAL_LINES;
            break;
        case QUAD_OUTPUT:
        case QUAD_IO:
        case QUAD_CONTINUOUS:
        case 9:
            SPI0->control |= QUAD_LINES;
            break;
    }
}

static void receive_lanes(uint8_t *data, uint16_t length)
{
    unsigned mode = read_mode();
    SPI0->control |= SPI_READ;
    set_width(mode);
    while (length--)
        *data++ = receive_lane_byte();
    SPI0->control &= ~SPI_WIDTH_MASK;
}

uint8_t nor_receive_byte(void)
{
    SPI0->control |= SPI_BIDIRECTIONAL;
    SPI0->control |= SPI_READ;
    SPI0->data = 0xff;
    nor_wait();
    uint8_t value = SPI0->data;
    SPI0->control &= ~SPI_BIDIRECTIONAL;
    return value;
}

static void send_lanes(const uint8_t *data, uint16_t length)
{
    unsigned mode = read_mode();
    SPI0->control &= ~SPI_READ;
    set_width(mode);
    while (length--) {
        SPI0->data = *data++;
        nor_wait();
    }
    SPI0->control &= ~SPI_WIDTH_MASK;
}

int nor_read_data(void *data, uint32_t offset, uint16_t length, bool restart)
{
    unsigned mode = read_mode();
    uint8_t header[4] = {offset >> 16, offset >> 8, offset, 0};
    if (mode > QUAD_CONTINUOUS)
        return -1;

    nor_select(false);
    switch (mode) {
        case SINGLE:
            nor_send_byte(0x03);
            nor_send_address(offset);
            break;
        case FAST:
            nor_send_byte(0x0b);
            nor_send_address(offset);
            nor_receive_byte();
            break;
        case DUAL_OUTPUT:
        case QUAD_OUTPUT:
            nor_send_byte(mode == DUAL_OUTPUT ? 0x3b : 0x6b);
            nor_send_address(offset);
            receive_lanes(header, mode == DUAL_OUTPUT ? 2 : 4);
            break;
        case DUAL_IO:
        case DUAL_CONTINUOUS:
            if (mode == DUAL_CONTINUOUS)
                header[3] = CONTINUE;
            if (mode == DUAL_IO || restart)
                nor_send_byte(0xbb);
            send_lanes(header, sizeof header);
            break;
        case QUAD_IO:
        case QUAD_CONTINUOUS:
            if (mode == QUAD_CONTINUOUS)
                header[3] = CONTINUE;
            if (mode == QUAD_IO || restart)
                nor_send_byte(0xeb);
            send_lanes(header, sizeof header);
            receive_lanes(header, 2);
            break;
    }
    receive_lanes(data, length);
    nor_select(true);
    return length;
}

bool nor_exit_continuous(void)
{
    unsigned mode = read_mode();
    if (mode != DUAL_CONTINUOUS && mode != QUAD_CONTINUOUS)
        return false;
    nor_select(false);
    if (mode == DUAL_CONTINUOUS)
        nor_send_byte(0xff);
    nor_send_byte(0xff);
    nor_select(true);
    return true;
}

void nor_dma(const void *data, unsigned length)
{
    SPI0->address = (uintptr_t)data;
    SPI0->count = length;
    nor_wait();
}

void nor_resume_continuous(void)
{
    uint8_t dummy;
    nor_read_data(&dummy, 0, 1, true);
}
