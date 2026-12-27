#include "input/gamepad.h"
#include <stdint.h>

const uint8_t xbox_buttons[] = {[PAD_Y] = 3,      [PAD_B] = 1,     [PAD_A] = 0,   [PAD_X] = 2,
                                [PAD_LB] = 4,     [PAD_RB] = 5,    [PAD_LT] = 16, [PAD_RT] = 17,
                                [PAD_SELECT] = 6, [PAD_START] = 7, [PAD_LS] = 8,  [PAD_RS] = 9};

const uint8_t simple_buttons[] = {[PAD_Y] = 3,      [PAD_B] = 1,     [PAD_A] = 0,   [PAD_X] = 2,
                                  [PAD_LB] = 4,     [PAD_RB] = 5,    [PAD_LT] = 6,  [PAD_RT] = 7,
                                  [PAD_SELECT] = 8, [PAD_START] = 9, [PAD_LS] = 10, [PAD_RS] = 11};

const uint8_t switch_buttons[] = {
    [PAD_Y] = 0,   [PAD_B] = 2,     [PAD_A] = 3,     [PAD_X] = 1,      [PAD_LB] = 22,
    [PAD_RB] = 6,  [PAD_LT] = 23,   [PAD_RT] = 7,    [PAD_SELECT] = 8, [PAD_START] = 9,
    [PAD_LS] = 11, [PAD_RS] = 10,   [PAD_LEFT] = 19, [PAD_DOWN] = 16,  [PAD_RIGHT] = 18,
    [PAD_UP] = 17, [PAD_HOME] = 12, [PAD_MENU] = 13};

_Static_assert(sizeof xbox_buttons == 12 && sizeof simple_buttons == 12 &&
                   sizeof switch_buttons == 18,
               "Report button map sizes");
