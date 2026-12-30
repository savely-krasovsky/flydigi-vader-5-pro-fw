#include "kernel/interrupt.h"
#include "kernel/context.h"

static volatile unsigned lock_depth;

/* Keeps the other accesses to memory inside the lock. */
#define COMPILER_BARRIER() __asm__ volatile("" ::: "memory")

/* In RAM for the code that changes the clock or the pins of the flash. */
KERNEL_RAM(lock) void local_irq_disable(void)
{
    __builtin_pi32v2_cli();
    COMPILER_BARRIER();
    ++lock_depth;
    COMPILER_BARRIER();
}

KERNEL_RAM(unlock) void local_irq_enable(void)
{
    COMPILER_BARRIER();
    unsigned depth = --lock_depth;
    if (depth == 0)
        __asm__ volatile("sti" ::: "memory");
}

/* The vectors are the last 256 bytes of the low RAM bank. A control word has
 * four bits for each of eight sources: the enable bit, then the priority. */
extern InterruptHandler volatile _IRQ_MEM_ADDR[];
#define IRQ_CONTROL ((volatile unsigned *)0x10f100)

void request_irq(uint8_t source, uint8_t priority, InterruptHandler handler, uint8_t cpu)
{
    (void)cpu; /* BR23 has one core. */
    enum { SOURCES_PER_WORD = 8, SLOT_BITS = 4, SLOT_MASK = 15, PRIORITY_MASK = 7 };
    _IRQ_MEM_ADDR[source] = handler;
    unsigned shift = SLOT_BITS * (source % SOURCES_PER_WORD);
    volatile unsigned *control = &IRQ_CONTROL[source / SOURCES_PER_WORD];
    unsigned slot = ((priority & PRIORITY_MASK) << 1) | 1;
    local_irq_disable();
    *control = (*control & ~((unsigned)SLOT_MASK << shift)) | (slot << shift);
    local_irq_enable();
}

KERNEL_RAM(core) int interrupt_masked(void)
{
    /* Both interrupt enable bits must be set to block on a mutex. */
    enum { ENABLE = 3u << 8 };
    return (interrupt_config() & ENABLE) != ENABLE;
}
