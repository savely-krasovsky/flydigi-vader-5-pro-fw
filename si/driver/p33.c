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

/* Bit 15 selects the RTC bank. The ten-bit register address spans
 * the first two bytes of every command. */
static void begin(uint16_t address, Operation operation)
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
}

static void end(void)
{
    P33->control &= ~(SELECT | RTC);
    interrupt_unlock();
}

static uint8_t transaction(uint16_t address, Operation operation, uint8_t value)
{
    begin(address, operation);
    uint8_t result = p33_transfer(value);
    end();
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

/* PMU timer registers stream most significant byte first. The select
 * line stays asserted across a complete counter or wake/period pair. */
static uint32_t read_word(void)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; i++)
        value = (value << 8) | p33_transfer(0);
    return value;
}

static void write_word(uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) {
        p33_transfer(value >> 24);
        value <<= 8;
    }
}

uint32_t p33_read_period(uint8_t address)
{
    begin(address, READ);
    uint32_t period = read_word();
    end();
    return period;
}

uint32_t p33_read_counter(uint8_t select)
{
    begin(P3_LP_CNTRD0, SET);
    p33_transfer(select);
    p33_transfer(0);
    uint32_t count = read_word();
    end();
    return count;
}

void p33_program_timer(uint8_t address, uint32_t wake, uint32_t period)
{
    begin(address, WRITE);
    write_word(wake);
    write_word(period);
    end();
}

void p33_set_delays(const uint8_t delays[7])
{
    begin(P3_LP_STB0_STB1, WRITE);
    for (unsigned i = 0; i < 6; i += 2)
        p33_transfer(delays[i] | delays[i + 1] << 4);
    p33_transfer(delays[6]);
    end();
}
