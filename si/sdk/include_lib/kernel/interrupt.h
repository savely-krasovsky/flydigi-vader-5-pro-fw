#ifndef SI_INTERRUPT_H
#define SI_INTERRUPT_H

#include <stdint.h>

/* PI32v2 switches stacks on entry. The interrupt ABI preserves PSR, RETI and
 * any clobbered registers, and returns with RTI instead of RTS. */
#define INTERRUPT __attribute__((interrupt("")))

/* Supply strict prototypes for the SDK's K&R declarations and the host tests. */
void local_irq_disable(void); // NOLINT(readability-redundant-declaration)
void local_irq_enable(void);  // NOLINT(readability-redundant-declaration)
int interrupt_masked(void);

/* Order buffer accesses around an IRQ flag without masking interrupts.
 * At -Oz a plain inline function here can turn into a call into flash. */
#define irq_barrier() __asm__ volatile("" ::: "memory")

/* CSYNC drains the pipeline before the first access to a shared object. */
#define critical_enter()                                                                           \
    do {                                                                                           \
        local_irq_disable();                                                                       \
        __asm__ volatile("csync;" ::: "memory");                                                   \
    } while (0)

/* The low byte of ICFG records active interrupt priorities. Functions in RAM read
 * it, and must not gain a call into flash. */
static inline __attribute__((always_inline)) unsigned interrupt_config(void)
{
    unsigned flags;
    __asm__ volatile("%0 = icfg" : "=r"(flags));
    return flags;
}

#define interrupt_active() (interrupt_config() & 0xff)

#endif
