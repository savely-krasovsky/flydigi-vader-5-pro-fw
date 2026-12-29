#ifndef SI_TRACE_H
#define SI_TRACE_H

#include <stdint.h>

/* RETS holds the return address of the last call. The log that took the value
 * is not in this firmware. */
static inline void trace_caller(void)
{
    uintptr_t address;
    __asm__ volatile("%0 = rets" : "=r"(address));
}

/* The same for a fatal wake: the interrupted address and the stacks. */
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
