#include "system/context.h"
#include "system/interrupt.h"

static volatile unsigned lock_depth;

/* Volatile protects the counter itself. The compiler fence also keeps
 * ordinary memory accesses inside the masked interval. No bus drain is
 * required here. The scheduler issues CSYNC in critical_enter(). */
#define COMPILER_BARRIER() __asm__ volatile("" ::: "memory")

/* Keep both entry points in RAM for clients that change the flash
 * clock or pin mux while holding the scheduler lock. */
KERNEL_RAM(lock) void interrupt_lock(void)
{
    __builtin_pi32v2_cli();
    unsigned depth = lock_depth;
    /* The three-operand add and its memory clobber keep the increment
     * between the two volatile accesses after CLI. */
    __asm__ volatile("%0 = %0 + 1" : "+r"(depth) : : "memory");
    lock_depth = depth;
}

KERNEL_RAM(unlock) void interrupt_unlock(void)
{
    COMPILER_BARRIER();
    unsigned depth = --lock_depth;
    /* A pending IRQ saves the instruction immediately after STI in RETI.
     * Keep the unsigned nesting check and unmask together at the return
     * boundary. The saved PC can survive in an unread record on app_core's
     * stack when the flash is empty. */
    __asm__ volatile("if (%[depth] > 0) goto 1f\n"
                     "sti\n"
                     "1:"
                     :
                     : [depth] "r"(depth)
                     : "memory");
}

/* BR23 stores vectors in the last 256 bytes of the low RAM bank. A control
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

KERNEL_RAM(core) int interrupt_masked(void)
{
    /* Both interrupt enable bits must be set to block on a mutex. */
    enum { ENABLE = 3u << 8 };
    return (interrupt_config() & ENABLE) != ENABLE;
}
