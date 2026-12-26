#ifndef SI_BOARD_IO_H
#define SI_BOARD_IO_H

#include <stdbool.h>

void board_io_start(void);
bool board_wake_held(void);
bool board_home_released(void);

#endif
