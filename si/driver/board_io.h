#ifndef SI_BOARD_IO_H
#define SI_BOARD_IO_H

#include <stdbool.h>

enum { WAKE_PIN = 1u << 15 };

void board_io_start(void);
void board_pulse(void);
void board_release_pulse(void);
void board_wake_init(void);
bool board_wake_held(void);
bool board_home_released(void);

#endif
