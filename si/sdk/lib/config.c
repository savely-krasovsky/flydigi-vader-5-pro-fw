#include <stdio.h>

/* The controller enables Classic and LE with logging disabled. */
enum { CLASSIC = 1, LOW_ENERGY = 2 };
const int config_btctler_modules = CLASSIC | LOW_ENERGY;
/* A failed assertion halts in cpu_assert_debug instead of resetting. */
const int config_asser = 1;

/* The libraries call this. */
void log_print(int level, const char *tag, const char *format, ...);
void log_print(int level, const char *tag, const char *format, ...)
{
    (void)level;
    (void)tag;
    (void)format;
}

/* Newer AC63 controllers also call printf. Without CONFIG_DEBUG_ENABLE
 * the SDK reports zero characters written to the console. */
int printf(const char *format, ...)
{
    (void)format;
    return 0;
}
