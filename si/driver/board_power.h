#ifndef SI_BOARD_POWER_H
#define SI_BOARD_POWER_H

#include "driver/br23.h"
#include "driver/p33.h"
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

/* Service mode is requested by Main or by the USB maintenance command. */
static inline _Noreturn void board_boot_service(void)
{
    enum { BOOT_SERVICE = 2 };
    nvram_set_boot_state(BOOT_SERVICE);
    p33_and(P3_ANA_LAT, 0xff);
    POWER_CONTROL |= RESET_CPU;
    for (;;) {
    }
}

void board_power_setup(void);
void board_sleep_enter(unsigned stage);
void board_sleep_exit(uint32_t usec);
void board_power_off(void);
void board_disconnect_usb(void);

#endif
