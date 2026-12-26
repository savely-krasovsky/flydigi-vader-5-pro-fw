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

NOR_RAM int nor_receive_lanes(void *buffer, uint16_t length)
{
    uint8_t *data = buffer;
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

NOR_RAM int nor_send_lanes(const void *buffer, uint16_t length)
{
    const uint8_t *data = buffer;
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

/* In I/O modes the three address bytes and the continuation byte
 * travel on the same lines as the payload. Output modes use the same
 * scratch space to discard dummy cycles before the first data byte. */
typedef struct {
    uint8_t high, middle, low, mode;
} ReadHeader;

_Static_assert(sizeof(ReadHeader) == 4 && offsetof(ReadHeader, mode) == 3, "SPI NOR read header");

enum {
    CONTINUE = 0xa0,
    READ = 0x03,
    FAST_READ = 0x0b,
    DUAL_OUT_READ = 0x3b,
    QUAD_OUT_READ = 0x6b,
    DUAL_IO_READ = 0xbb,
    QUAD_IO_READ = 0xeb
};

NOR_RAM int nor_read_data(void *data, uint32_t offset, uint16_t length, bool restart)
{
    unsigned mode = (SFC->control >> 8) & 15;
    ReadHeader header;
    switch (mode) {
        case NOR_SINGLE:
            nor_select(false);
            nor_send_byte(READ);
            nor_send_address(offset);
            break;
        case NOR_FAST:
            nor_select(false);
            nor_send_byte(FAST_READ);
            nor_send_address(offset);
            nor_receive_byte();
            break;
        case NOR_DUAL_OUTPUT:
            nor_select(false);
            nor_send_byte(DUAL_OUT_READ);
            nor_send_address(offset);
            nor_receive_lanes(&header, 2);
            break;
        case NOR_QUAD_OUTPUT:
            nor_select(false);
            nor_send_byte(QUAD_OUT_READ);
            nor_send_address(offset);
            nor_receive_lanes(&header, 4);
            break;
        case NOR_DUAL_IO:
            header = (ReadHeader){offset >> 16, offset >> 8, offset, 0};
            nor_select(false);
            nor_send_byte(DUAL_IO_READ);
            nor_send_lanes(&header, sizeof header);
            break;
        case NOR_QUAD_IO:
            header = (ReadHeader){offset >> 16, offset >> 8, offset, 0};
            nor_select(false);
            nor_send_byte(QUAD_IO_READ);
            nor_send_lanes(&header, sizeof header);
            nor_receive_lanes(&header, 2);
            break;
        case NOR_DUAL_CONTINUOUS:
            header = (ReadHeader){offset >> 16, offset >> 8, offset, CONTINUE};
            nor_select(false);
            if (restart)
                nor_send_byte(DUAL_IO_READ);
            nor_send_lanes(&header, sizeof header);
            break;
        case NOR_QUAD_CONTINUOUS:
            header = (ReadHeader){offset >> 16, offset >> 8, offset, CONTINUE};
            nor_select(false);
            if (restart)
                nor_send_byte(QUAD_IO_READ);
            nor_send_lanes(&header, sizeof header);
            nor_receive_lanes(&header, 2);
            break;
        default:
            return -1;
    }
    nor_receive_lanes(data, length);
    nor_select(true);
    return length;
}
