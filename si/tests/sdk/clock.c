#include "driver/cpu/br23/asm/clock.h"

_Static_assert(_Generic(&clk_get, int (*)(const char *): 1, default: 0), "clk_get");

/* Leave both callbacks unresolved so the object records their order. */
void probe_enter(void);
void probe_exit(void);
CLOCK_CRITICAL_HANDLE_REG(probe, probe_enter, probe_exit);
