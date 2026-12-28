#ifndef SI_STATE_H
#define SI_STATE_H

/* The variables of a module are in one static struct. The attribute keeps it
 * one: the compiler otherwise makes a variable of each field, and the tests
 * and the debugger no longer find them by name. */
#define MODULE_STATE static __attribute__((used))

#endif
