#include "driver/clock.h"
#include "driver/clock_lookup.h"

/* All production clock queries have constant names and are inlined.
 * The component link also exercises the variable-name entry point. */
int clock_rate(const char *name) __attribute__((alias("clock_lookup")));
