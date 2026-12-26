#include "driver/nor_spi.h"
#include "driver/br23.h"
#include "driver/spi_regs.h"

/* Both the code and the choice of bus width must remain available
 * while SFC is disabled. The named RAM section keeps the compiler
 * from placing a switch lookup table in flash. */
#define NOR_RAM __attribute__((section(".ram_code.nor")))

NOR_RAM void nor_wait(void)
{
    __builtin_pi32v2_csync();
    while (!(SPI0->control & SPI_PENDING)) {
    }
    SPI0->control |= SPI_CLEAR;
}

NOR_RAM void nor_send_byte(uint8_t value)
{
    SPI0->control |= SPI_BIDIRECTIONAL;
    SPI0->control &= ~SPI_READ;
    SPI0->data = value;
    nor_wait();
    SPI0->control &= ~SPI_BIDIRECTIONAL;
}

NOR_RAM void nor_send_address(uint32_t offset)
{
    nor_send_byte(offset >> 16);
    nor_send_byte(offset >> 8);
    nor_send_byte(offset);
}

/* Direction and bus width are owned by the caller. */
NOR_RAM uint8_t nor_read_lane(void)
{
    SPI0->data = 0xff;
    nor_wait();
    return SPI0->data;
}

/* The lane controller also recognizes modes 8 and 9 even though the
 * read command dispatcher rejects those two modes. Sample SFC once. */
enum { DUAL_LINES = 1u << 10, QUAD_LINES = 2u << 10 };
#define DUAL_MODE(m)                                                                               \
    ((m) == NOR_DUAL_OUTPUT || (m) == NOR_DUAL_IO || (m) == NOR_DUAL_CONTINUOUS || (m) == 8)
#define QUAD_MODE(m)                                                                               \
    ((m) == NOR_QUAD_OUTPUT || (m) == NOR_QUAD_IO || (m) == NOR_QUAD_CONTINUOUS || (m) == 9)

NOR_RAM int nor_receive_lanes(uint8_t *data, uint16_t length)
{
    unsigned mode = (SFC->control >> 8) & 15;
    SPI0->control |= SPI_READ;
    unsigned width = 0;
    if (DUAL_MODE(mode))
        width = DUAL_LINES;
    else if (QUAD_MODE(mode))
        width = QUAD_LINES;
    if (width)
        SPI0->control |= width;
    while (length--)
        *data++ = nor_read_lane();
    SPI0->control &= ~SPI_WIDTH_MASK;
    return 0;
}

NOR_RAM uint8_t nor_receive_byte(void)
{
    SPI0->control |= SPI_BIDIRECTIONAL;
    SPI0->control |= SPI_READ;
    SPI0->data = 0xff;
    nor_wait();
    uint8_t value = SPI0->data;
    SPI0->control &= ~SPI_BIDIRECTIONAL;
    return value;
}

NOR_RAM void nor_send_lane(uint8_t value)
{
    SPI0->data = value;
    nor_wait();
}

NOR_RAM int nor_send_lanes(const uint8_t *data, uint16_t length)
{
    unsigned mode = (SFC->control >> 8) & 15;
    SPI0->control &= ~SPI_READ;
    unsigned width = 0;
    if (DUAL_MODE(mode))
        width = DUAL_LINES;
    else if (QUAD_MODE(mode))
        width = QUAD_LINES;
    if (width)
        SPI0->control |= width;
    while (length--)
        nor_send_lane(*data++);
    SPI0->control &= ~SPI_WIDTH_MASK;
    return 0;
}
