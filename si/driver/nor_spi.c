#include "driver/nor_spi.h"
#include "driver/br23.h"
#include "driver/spi_regs.h"

enum { CONTINUE = 0xa0 };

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

int nor_read_data(void *data, uint32_t offset, uint16_t length, bool restart)
{
    unsigned mode = read_mode();
    uint8_t header[4] = {offset >> 16, offset >> 8, offset, 0};
    if (mode > NOR_QUAD_CONTINUOUS)
        return -1;

    nor_select(false);
    switch (mode) {
        case NOR_SINGLE:
            nor_send_byte(0x03);
            nor_send_address(offset);
            break;
        case NOR_FAST:
            nor_send_byte(0x0b);
            nor_send_address(offset);
            nor_receive_byte();
            break;
        case NOR_DUAL_OUTPUT:
        case NOR_QUAD_OUTPUT:
            nor_send_byte(mode == NOR_DUAL_OUTPUT ? 0x3b : 0x6b);
            nor_send_address(offset);
            nor_receive_lanes(header, mode == NOR_DUAL_OUTPUT ? 2 : 4);
            break;
        case NOR_DUAL_IO:
        case NOR_DUAL_CONTINUOUS:
            if (mode == NOR_DUAL_CONTINUOUS)
                header[3] = CONTINUE;
            if (mode == NOR_DUAL_IO || restart)
                nor_send_byte(0xbb);
            nor_send_lanes(header, sizeof header);
            break;
        case NOR_QUAD_IO:
        case NOR_QUAD_CONTINUOUS:
            if (mode == NOR_QUAD_CONTINUOUS)
                header[3] = CONTINUE;
            if (mode == NOR_QUAD_IO || restart)
                nor_send_byte(0xeb);
            nor_send_lanes(header, sizeof header);
            nor_receive_lanes(header, 2);
            break;
    }
    nor_receive_lanes(data, length);
    nor_select(true);
    return length;
}

bool nor_exit_continuous(void)
{
    unsigned mode = read_mode();
    if (mode != NOR_DUAL_CONTINUOUS && mode != NOR_QUAD_CONTINUOUS)
        return false;
    nor_select(false);
    if (mode == NOR_DUAL_CONTINUOUS)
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
