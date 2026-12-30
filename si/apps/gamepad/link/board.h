#ifndef SI_BOARD_H
#define SI_BOARD_H

#include "link/wire.h"
#include "link/upload.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t left, right;
} BoardMotors;

/* Forget the pairing and the motors when the bus starts. */
void board_start(void);

/* Where the chunks of an animation and of the colours are put together. */
Upload *board_animation(void);
Upload *board_colors(void);

/* What Main showed last. */
DisplayState *board_display(void);

/* The pairing state that Main reads in the exchange. */
enum { PAIRING_INITIAL = 3 };
uint8_t board_pairing(void);
void board_set_pairing(uint8_t pairing);
void board_update_pairing(void);

/* Firmware revision reported by Main. */
uint16_t main_version(void);

/* Whether the LEDs show the link, or only the charge. */
void board_set_display(bool enabled);
bool board_display_enabled(void);

/* The motor levels for Main. Its exchange reads both in an interrupt, which
 * never sees only one of them changed. */
void board_set_motors(uint8_t left, uint8_t right);
/* The same from the interrupt of the bus, which takes no lock: no interrupt
 * has a priority above its own. */
void board_latch_motors(uint8_t left, uint8_t right);
/* The levels, the right one read first, as SI reads them. */
BoardMotors board_motors(void);

#endif
