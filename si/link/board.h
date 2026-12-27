#ifndef SI_BOARD_H
#define SI_BOARD_H

#include "link/upload.h"

enum { PAIRING_INITIAL = 3 };

typedef struct {
    Upload animation, colors;
    uint8_t pairing;
    uint32_t display_enabled;
    DisplayState display;
    uint8_t left, right;
} Board;

_Static_assert(sizeof(Board) == 48 && offsetof(Board, colors) == 16, "upload ports");
_Static_assert(offsetof(Board, pairing) == 32 && offsetof(Board, display_enabled) == 36, "link");
_Static_assert(offsetof(Board, display) == 40 && offsetof(Board, left) == 45 &&
                   offsetof(Board, right) == 46,
               "feedback");

extern Board board;

void board_update_pairing(void);

#endif
