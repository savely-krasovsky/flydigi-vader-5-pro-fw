#ifndef SI_BOARD_POWER_H
#define SI_BOARD_POWER_H

#include <stdint.h>

_Noreturn void board_boot_service(void);
void board_power_setup(void);
void board_sleep_enter(unsigned stage);
void board_sleep_exit(uint32_t usec);
void board_power_off(void);
void board_disconnect_usb(void);

#endif
