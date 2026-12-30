#include "kernel/interrupt.h"
#include "kernel/context.h"

static volatile unsigned lock_depth;

/* In RAM for the code that changes the clock or the pins of the flash. */
KERNEL_RAM(lock) void local_irq_disable(void)
{
    __builtin_pi32v2_cli();
    irq_barrier();
    ++lock_depth;
    irq_barrier();
}

KERNEL_RAM(unlock) void local_irq_enable(void)
{
    irq_barrier();
    unsigned depth = --lock_depth;
    if (depth == 0)
        __asm__ volatile("sti" ::: "memory");
}

KERNEL_RAM(core) int interrupt_masked(void)
{
    /* Both interrupt enable bits must be set to block on a mutex. */
    enum { ENABLE = 3u << 8 };
    return (interrupt_config() & ENABLE) != ENABLE;
}
