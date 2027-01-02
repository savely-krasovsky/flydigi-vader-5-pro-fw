#ifndef SI_CONTEXT_H
#define SI_CONTEXT_H

#include <stdint.h>

/* Code that has to run while the flash is off is in RAM. */
#define KERNEL_RAM(group) __attribute__((section(".ram_code.os." #group)))

uint32_t ucPortCountLeadingZeros(uint32_t value);
void context_irq(void);
void scheduler_switched(void);

#endif
