#ifndef SI_STACK_H
#define SI_STACK_H

#include "kernel/task.h"

enum { STACK_SLOTS = 15, STACK_PAGES = STACK_SLOTS * 32 };

void vStackMemoryInit(void);
uint32_t *stack_allocate(unsigned bytes);
void stack_release(uint32_t *base);
uint32_t *stack_prepare(uint32_t *top, TaskEntry entry, void *arg);
uint32_t *stack_base(Task *task);
void stack_activate(Task *task);
/* Only the assembly context handler may enter this function. */
void stack_switch(void);

#endif
