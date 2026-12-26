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
void interrupt_register(uint8_t source, uint8_t priority, InterruptHandler handler);
void interrupt_lock(void);
void interrupt_unlock(void);
int interrupt_masked(void);

/* The BR23 RTOS port drains the pipeline after masking interrupts and
 * before accessing a scheduler or queue object. */
#define critical_enter()                                                                           \
    do {                                                                                           \
        interrupt_lock();                                                                          \
        __asm__ volatile("csync;");                                                                \
    } while (0)

/* The low byte of ICFG records active interrupt priorities. */
static inline unsigned interrupt_config(void)
{
    unsigned flags;
    __asm__ volatile("%0 = icfg" : "=r"(flags));
    return flags;
}

static inline unsigned interrupt_active(void)
{
    return interrupt_config() & 0xff;
}

#endif
