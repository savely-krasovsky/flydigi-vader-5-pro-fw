#ifndef SI_CONTEXT_H
#define SI_CONTEXT_H

#define SCHEDULER_RUNNING_OFFSET 4

#ifndef __ASSEMBLER__
void context_irq(void);
_Noreturn void context_enter(void);
_Noreturn void context_start(void);
#endif

#endif
