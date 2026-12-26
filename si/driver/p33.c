#include "driver/p33.h"
#include "driver/p33_bus.h"

/* The PMU stays accessible while SFC is offline. Keep this bus in RAM
 * through LTO, including calls between the register and byte layers. */
#define P33_RAM __attribute__((section(".ram_code.p33")))

enum { BUSY = 1u << 1, START = 1u << 4, READ_CLOCK = 0x5e };

P33_RAM uint8_t p33_transfer(uint8_t value)
{
    P33->data = value;
    P33->control |= START;
    while (P33->control & BUSY) {
    }
    return P33->data;
}

P33_RAM void p33_and(uint16_t address, uint8_t mask)
{
    P33_BEGIN(address, P33_MASK);
    p33_transfer(mask);
    P33_END();
}

P33_RAM void p33_or(uint16_t address, uint8_t mask)
{
    P33_BEGIN(address, P33_SET);
    p33_transfer(mask);
    P33_END();
}

P33_RAM uint8_t p33_read(uint16_t address)
{
    P33_BEGIN(address, P33_READ);
    uint8_t result = p33_transfer(READ_CLOCK);
    P33_END();
    return result;
}

P33_RAM void p33_write(uint16_t address, uint8_t value)
{
    P33_BEGIN(address, P33_WRITE);
    p33_transfer(value);
    P33_END();
}

P33_RAM void p33_update(uint16_t address, unsigned shift, unsigned width, uint8_t value)
{
    unsigned bits = ~(~0u << width);
    uint8_t current = p33_read(address);
    p33_write(address, (current & ~(bits << shift)) | ((value & bits) << shift));
}

P33_RAM void p33_reset(void)
{
    p33_update(P3_PR_PWR, 4, 1, 1);
}
