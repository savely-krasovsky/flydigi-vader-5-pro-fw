#ifndef SI_SLEEP_SOURCE_H
#define SI_SLEEP_SOURCE_H

#include "driver/power.h"

/* A live change of clock passes NULL and retains the board's calibration. */
void select_sleep_clock(const PowerConfig *startup);

#endif
