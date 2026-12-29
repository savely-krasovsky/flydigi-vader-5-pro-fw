#include <stdio.h>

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
