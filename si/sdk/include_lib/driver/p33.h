#ifndef SI_P33_H
#define SI_P33_H

#include "driver/cpu/br23/asm/power/p33.h"
#include <stdint.h>

/* P3_WKUP_SRC and, for the 5 V input, P3_WKUP_SUB */
enum {
    WAKE_BY_PORT = 1u << 1,
    WAKE_BY_SUPPLY = 1u << 3,
    WAKE_BY_FULL = 1u << 6,
    WAKE_BY_FAULT = 1u << 7,

    WAKE_BY_LVCMP = 1u << 0,
    WAKE_BY_LDO5V = 1u << 1,
    WAKE_BY_L5DEM = 1u << 2
};

/* P3_WDT_CON and P3_PR_PWR */
enum { WATCHDOG_ENABLE = 1u << 4, WATCHDOG_CLEAR = 1u << 6, PMU_RESET = 1u << 4 };

/* The shift and the width that P33_CON_SET() takes, from the mask of a field. */
#define P33_FIELD(mask) (unsigned)__builtin_ctz(mask), (unsigned)__builtin_popcount(mask)

void p33_reset(void);

#endif
