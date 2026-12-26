/* BR23 primitives needed when the serial flash interface is offline. */
#include "driver/p33.h"
#include "driver/p33_bus.h"

static volatile unsigned lock_depth;

/* Volatile protects the counter itself. The compiler fence also keeps
 * ordinary memory accesses inside the masked interval. No bus drain is
 * required here. The scheduler issues CSYNC in critical_enter(). */
#define COMPILER_BARRIER() __asm__ volatile("" ::: "memory")

/* The bus and its IRQ gates live in separate regions of internal RAM. */
__attribute__((section(".text.interrupt_lock"))) void interrupt_lock(void)
{
    __builtin_pi32v2_cli();
    unsigned depth = lock_depth;
    COMPILER_BARRIER();
    lock_depth = depth + 1;
}

__attribute__((section(".text.interrupt_unlock"))) void interrupt_unlock(void)
{
    COMPILER_BARRIER();
    if (--lock_depth == 0)
        __builtin_pi32v2_sti();
}

enum { BUSY = 1u << 1, START = 1u << 4, READ_CLOCK = 0x5e };

uint8_t p33_transfer(uint8_t value)
{
    P33->data = value;
    P33->control |= START;
    while (P33->control & BUSY) {
    }
    return P33->data;
}

void p33_and(uint16_t address, uint8_t mask)
{
    P33_BEGIN(address, P33_MASK);
    p33_transfer(mask);
    P33_END();
}

void p33_or(uint16_t address, uint8_t mask)
{
    P33_BEGIN(address, P33_SET);
    p33_transfer(mask);
    P33_END();
}

uint8_t p33_read(uint16_t address)
{
    P33_BEGIN(address, P33_READ);
    uint8_t result = p33_transfer(READ_CLOCK);
    P33_END();
    return result;
}

void p33_write(uint16_t address, uint8_t value)
{
    P33_BEGIN(address, P33_WRITE);
    p33_transfer(value);
    P33_END();
}

void p33_update(uint16_t address, unsigned shift, unsigned width, uint8_t value)
{
    unsigned bits = ~(~0u << width);
    uint8_t current = p33_read(address);
    p33_write(address, (current & ~(bits << shift)) | ((value & bits) << shift));
}

void p33_reset(void)
{
    p33_update(P3_PR_PWR, 4, 1, 1);
}
