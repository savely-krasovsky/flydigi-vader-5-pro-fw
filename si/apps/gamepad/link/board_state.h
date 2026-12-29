#ifndef SI_BOARD_STATE_H
#define SI_BOARD_STATE_H

#include "apps/gamepad/link/board.h"
#include "apps/gamepad/link/upload.h"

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

#endif
