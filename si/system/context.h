#ifndef SI_CONTEXT_H
#define SI_CONTEXT_H

void context_irq(void);
_Noreturn void context_enter(void);
_Noreturn void context_start(void);

#endif
