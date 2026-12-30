#ifndef SI_INTERRUPT_H
#define SI_INTERRUPT_H

#include <stdint.h>

/* PI32v2 switches stacks on entry. The interrupt ABI preserves PSR, RETI and
 * any clobbered registers, and returns with RTI instead of RTS. */
#define INTERRUPT __attribute__((interrupt("")))

typedef void (*InterruptHandler)(void);

enum {
    IRQ_EXCEPTION = 1,
    IRQ_TICK = 3,
    IRQ_TIMER1 = 5,
    IRQ_TIMER3 = 7,
    IRQ_USB = 9,
    IRQ_RTC = 10,
    IRQ_PORT = 13,
    IRQ_SPI1 = 15,
    IRQ_ADC = 23,
    IRQ_RC_TIMER = 26,
    IRQ_CLASSIC_RX = 27,
    IRQ_CLASSIC_CLOCK = 28,
    IRQ_LP_TIMER0 = 34,
    IRQ_LP_TIMER1 = 35,
    IRQ_LE_RX = 38,
    IRQ_LE_EVENT = 39,
    IRQ_SPI2 = 44,
    IRQ_SWITCH = 60
};

/* Supply strict prototypes for the SDK's K&R declarations and the host tests. */
void local_irq_disable(void); // NOLINT(readability-redundant-declaration)
void local_irq_enable(void);  // NOLINT(readability-redundant-declaration)
int interrupt_masked(void);

/* CSYNC drains the pipeline before the first access to a shared object. */
#define critical_enter()                                                                           \
    do {                                                                                           \
        local_irq_disable();                                                                       \
        __asm__ volatile("csync;");                                                                \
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
