#ifndef SI_SYSTEM_LOG_H
#define SI_SYSTEM_LOG_H

#include <stddef.h>
#include <stdint.h>

void log_print(int level, const char *tag, const char *format, ...);

/* BR23 tests the channel before evaluating any message arguments. */
#define BR23_INFO(enabled, ...)                                                                    \
    do {                                                                                           \
        if (enabled)                                                                               \
            log_print(2, NULL, __VA_ARGS__);                                                       \
    } while (0)

#endif
