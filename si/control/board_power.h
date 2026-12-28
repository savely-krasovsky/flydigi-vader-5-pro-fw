#ifndef SI_BOARD_POWER_H
#define SI_BOARD_POWER_H

#include "driver/br23.h"
#include <stdint.h>

/* Isolate a bank with a single read-modify-write per pad register. */
#define BOARD_ISOLATE_PINS(port, mask)                                                             \
    do {                                                                                           \
        Gpio *const bank = (port);                                                                 \
        const unsigned pins = (mask);                                                              \
        bank->direction |= pins;                                                                   \
        bank->pullup &= ~pins;                                                                     \
        bank->pulldown &= ~pins;                                                                   \
        bank->digital &= ~pins;                                                                    \
    } while (0)

void board_power_setup(void);
void board_sleep_enter(unsigned stage);
void board_sleep_exit(uint32_t usec);
void board_power_off(void);
void shutdown_signal(void);

#endif
