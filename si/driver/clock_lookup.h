#ifndef SI_CLOCK_LOOKUP_H
#define SI_CLOCK_LOOKUP_H

/* The rate in Hz of the clock that a device runs from, by its name. A name
 * that is not known gives a negative code. */
int clock_lookup(const char *name);

#endif
