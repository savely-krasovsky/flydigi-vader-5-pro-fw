#ifndef SI_BOARD_IO_H
#define SI_BOARD_IO_H

#include <stdbool.h>

void board_io_start(void);
void board_usb_inputs(bool dp_pullup);
void board_pulse(void);
void board_release_pulse(void);

#endif
