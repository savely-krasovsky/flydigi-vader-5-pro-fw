#ifndef SI_BLUETOOTH_CONTROLLER_LOG_H
#define SI_BLUETOOTH_CONTROLLER_LOG_H

#include <stddef.h>
#include <stdint.h>

extern const uint8_t log_tag_const_i_HCI_LMP;
void log_print(int level, const char *tag, const char *format, ...);

/* BR23 tests the channel before evaluating any of the message arguments. */
#define HCI_LMP_INFO(...)                                                                          \
    do {                                                                                           \
        if (log_tag_const_i_HCI_LMP)                                                               \
            log_print(2, NULL, __VA_ARGS__);                                                       \
    } while (0)

#endif
