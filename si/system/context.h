#ifndef SI_CONTEXT_H
#define SI_CONTEXT_H

#define SCHEDULER_RUNNING_OFFSET 4

#ifndef __ASSEMBLER__
#include <stdint.h>

void context_irq(void);
_Noreturn void context_enter(uint32_t *frame);
_Noreturn void context_start(void);
#endif

#endif
