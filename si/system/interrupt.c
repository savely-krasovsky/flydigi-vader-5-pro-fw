#include "system/interrupt.h"

/* BR23 stores vectors in the last 256 bytes of internal RAM. A control
 * word covers eight sources, with the enable bit below the priority. */
#define VECTORS     ((InterruptHandler volatile *)0x2bf00)
#define IRQ_CONTROL ((volatile unsigned *)0x10f100)

void interrupt_register(uint8_t source, uint8_t priority, InterruptHandler handler)
{
    VECTORS[source] = handler;
    unsigned shift = 4 * (source % 8);
    volatile unsigned *control = &IRQ_CONTROL[source / 8];
    unsigned slot = ((priority & 7) << 1) | 1;
    interrupt_lock();
    *control = (*control & ~(15u << shift)) | (slot << shift);
    interrupt_unlock();
}

int interrupt_masked(void)
{
    /* Both interrupt enable bits must be set to block on a mutex. */
    enum { ENABLE = 3u << 8 };
    return (interrupt_config() & ENABLE) != ENABLE;
}
