#ifndef SI_BOARD_H
#define SI_BOARD_H

#include <stdbool.h>
#include <stdint.h>

enum { PAIRING_INITIAL = 3 };

/* The pairing state that Main reads in the exchange. */
uint8_t board_pairing(void);
void board_set_pairing(uint8_t pairing);
void board_update_pairing(void);

/* Whether the LEDs show the link, or only the charge. */
void board_set_display(bool enabled);

/* The motor levels for Main. Its exchange reads both in an interrupt, which
 * never sees only one of them changed. */
void board_set_motors(uint8_t left, uint8_t right);

#endif
