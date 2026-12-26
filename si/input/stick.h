#ifndef SI_STICK_H
#define SI_STICK_H

#include <stdint.h>

enum { STICK_AXES = 4, STICK_SAMPLES = 4 };

typedef struct {
    uint16_t center[STICK_AXES], low[STICK_AXES], high[STICK_AXES];
} StickCalibration;

_Static_assert(sizeof(StickCalibration) == 24, "stick calibration");

uint16_t stick_average(const int16_t samples[STICK_SAMPLES]);
void stick_filter(void);
void stick_update(void);

#endif
