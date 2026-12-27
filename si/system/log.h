#ifndef SI_SYSTEM_LOG_H
#define SI_SYSTEM_LOG_H

#include <stddef.h>
#include <stdint.h>

void log_print(int level, const char *tag, const char *format, ...);

/* BR23 tests the channel before evaluating any message arguments. */
#define BR23_LOG(level, enabled, ...)                                                              \
    do {                                                                                           \
        if (enabled)                                                                               \
            log_print(level, NULL, __VA_ARGS__);                                                   \
    } while (0)

#define BR23_DEBUG(enabled, ...) BR23_LOG(1, enabled, __VA_ARGS__)
#define BR23_INFO(enabled, ...)  BR23_LOG(2, enabled, __VA_ARGS__)

#endif
