#include "kernel/interrupt.h"

/* The vectors are the last 256 bytes of the low RAM bank. A control word has
 * four bits for each of eight sources: the enable bit, then the priority. */
extern InterruptHandler volatile ISR_BASE[];
#define IRQ_CONTROL ((volatile unsigned *)0x10f100)

void request_irq(uint8_t source, uint8_t priority, InterruptHandler handler, uint8_t cpu)
{
    (void)cpu; /* BR23 has one core. */
    enum { SOURCES_PER_WORD = 8, SLOT_BITS = 4, SLOT_MASK = 15, PRIORITY_MASK = 7 };
    ISR_BASE[source] = handler;
    unsigned shift = SLOT_BITS * (source % SOURCES_PER_WORD);
    volatile unsigned *control = &IRQ_CONTROL[source / SOURCES_PER_WORD];
    unsigned slot = ((priority & PRIORITY_MASK) << 1) | 1;
    local_irq_disable();
    *control = (*control & ~((unsigned)SLOT_MASK << shift)) | (slot << shift);
    local_irq_enable();
}
