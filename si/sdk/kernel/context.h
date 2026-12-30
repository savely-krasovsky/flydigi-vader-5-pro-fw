#ifndef SI_CONTEXT_H
#define SI_CONTEXT_H

#include <stdint.h>

/* Code that has to run while the flash is off is in RAM. */
#define KERNEL_RAM(group) __attribute__((section(".ram_code.os." #group)))

/* The condition is evaluated, but nothing reports a failure. */
#define kernel_assert(condition) ((void)(condition))

uint32_t ucPortCountLeadingZeros(uint32_t value);
void context_irq(void);
_Noreturn void context_start(void);

#endif
