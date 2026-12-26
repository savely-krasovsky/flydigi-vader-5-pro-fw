#include "driver/p33.h"
#include "driver/br23.h"
#include "system/interrupt.h"

enum {
    RTC_ADDRESS = 1u << 15,
    SELECT = 1u << 0,
    BUSY = 1u << 1,
    START = 1u << 4,
    RTC = 1u << 8,
    READ_CLOCK = 0x5e
};

typedef enum { WRITE = 0, SET = 0x20, MASK = 0x40, READ = 0x80 } Operation;

static uint8_t p33_transfer(uint8_t value)
{
    P33->data = value;
    P33->control |= START;
    while (P33->control & BUSY) {
    }
    return P33->data;
}

/* The RTC shares the three-byte P33 bus. Bit 15 selects the bank and
 * the ten-bit register address spans the first two bytes. */
static uint8_t transaction(uint16_t address, Operation operation, uint8_t value)
{
    interrupt_lock();
    if (address & RTC_ADDRESS) {
        P33->control |= SELECT | RTC;
    } else {
        P33->control &= ~RTC;
        P33->control |= SELECT;
    }
    p33_transfer(operation | ((address >> 8) & 3));
    p33_transfer(address);
    uint8_t result = p33_transfer(value);
    P33->control &= ~(SELECT | RTC);
    interrupt_unlock();
    return result;
}

void p33_and(uint16_t address, uint8_t mask)
{
    transaction(address, MASK, mask);
}

void p33_or(uint16_t address, uint8_t mask)
{
    transaction(address, SET, mask);
}

uint8_t p33_read(uint16_t address)
{
    return transaction(address, READ, READ_CLOCK);
}

void p33_write(uint16_t address, uint8_t value)
{
    transaction(address, WRITE, value);
}

void p33_update(uint16_t address, unsigned shift, unsigned width, uint8_t value)
{
    unsigned bits = (1u << width) - 1;
    uint8_t current = p33_read(address);
    p33_write(address, (current & ~(bits << shift)) | ((value & bits) << shift));
}

void p33_reset(void)
{
    p33_update(P3_PR_PWR, 4, 1, 1);
}
