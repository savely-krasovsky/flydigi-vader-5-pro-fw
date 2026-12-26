#ifndef SI_BOARD_IO_H
#define SI_BOARD_IO_H

#include "driver/br23.h"
#include <stdbool.h>

enum { WAKE_PIN = 1u << 15 };

/* Configure one contact at a time. Each pin needs a fresh read of the
 * port registers shared with the other keys and the display. */
#define BUTTON_INPUT_PULLUP(port, bit)                                                             \
    do {                                                                                           \
        Gpio *const bank = (port);                                                                 \
        const unsigned mask = 1u << (bit);                                                         \
        bank->pulldown &= ~mask;                                                                   \
        bank->pullup |= mask;                                                                      \
        bank->direction |= mask;                                                                   \
        bank->digital |= mask;                                                                     \
    } while (0)

void board_io_start(void);
void board_pulse(void);
void board_release_pulse(void);
void board_wake_init(void);
bool board_wake_held(void);
bool board_home_released(void);

#endif
