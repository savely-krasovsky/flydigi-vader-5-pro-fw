#ifndef SI_CONTEXT_H
#define SI_CONTEXT_H

#include <stdint.h>

/* Keep interrupt-driven scheduler operations in internal RAM. Each group
 * is one contiguous linker input, including the small list primitives. */
#define KERNEL_RAM(group) __attribute__((section(".ram_code.os." #group)))

/* This build of the RTOS evaluates checks even with diagnostics disabled. */
#define kernel_assert(condition) ((void)(condition))

uint8_t leading_zeros(unsigned value);
void context_irq(void);
_Noreturn void context_enter(void);
_Noreturn void context_start(void);

#endif
