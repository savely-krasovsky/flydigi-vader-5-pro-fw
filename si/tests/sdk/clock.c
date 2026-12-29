#include "include_lib/driver/cpu/br23/asm/clock.h"

/* Leave both callbacks unresolved so the object records their order. */
void probe_enter(void);
void probe_exit(void);
CLOCK_CRITICAL_HANDLE_REG(probe, probe_enter, probe_exit);
