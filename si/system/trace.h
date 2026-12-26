#ifndef SI_TRACE_H
#define SI_TRACE_H

#include <stdint.h>

/* The BR23 diagnostics sample the return address even with logging disabled.
 * RETS holds the return PC of the last call on this core. */
static inline void trace_caller(void)
{
    uintptr_t address;
    __asm__ volatile("%0 = rets" : "=r"(address));
}

/* A fatal wake source also records the interrupted PC and both stacks. */
static inline void trace_context(void)
{
    uintptr_t interrupted, stack, user, supervisor;
    trace_caller();
    __asm__ volatile("%0 = reti" : "=r"(interrupted));
    __asm__ volatile("%0 = sp" : "=r"(stack));
    __asm__ volatile("%0 = usp" : "=r"(user));
    __asm__ volatile("%0 = ssp" : "=r"(supervisor));
}

#endif
