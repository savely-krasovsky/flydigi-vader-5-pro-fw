#ifndef SI_CONTEXT_H
#define SI_CONTEXT_H

#include "system/task.h"

uint32_t *context_exchange(uint32_t *saved);
void context_irq(void);
_Noreturn void context_enter(uint32_t *frame);
_Noreturn void context_start(void);

#endif
