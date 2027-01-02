#ifndef SI_STACK_H
#define SI_STACK_H

#include "kernel/list.h"

enum { STACK_SLOTS = 15, STACK_PAGES = STACK_SLOTS * 32 };

void vStackMemoryInit(void);
void *pvPortVMallocStack(unsigned bytes);
void vPortVFreeStack(void *base);
void stack_activate(Task *task);
/* Only the assembly context handler may enter this function. */
void stack_switch(void);

#endif
