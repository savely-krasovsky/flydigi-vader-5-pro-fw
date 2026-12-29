#ifndef SI_SHUTDOWN_H
#define SI_SHUTDOWN_H

#include <stdint.h>

uint8_t shutdown_prepare(void);
_Noreturn void shutdown_power_off(void);

/* Provided by the board, which knows the USB device. */
void board_disconnect_usb(void);

uint8_t wake_sources(void);

#endif
