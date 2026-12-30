#ifndef SI_STICK_H
#define SI_STICK_H

#include <stdint.h>

enum { STICK_AXES = 4, STICK_SAMPLES = 4 };

typedef struct {
    uint16_t center[STICK_AXES], low[STICK_AXES], high[STICK_AXES];
} StickCalibration;

_Static_assert(sizeof(StickCalibration) == 24, "stick calibration");

/* Three bytes encode two little-endian 12-bit values for the Switch. */
typedef struct {
    uint8_t low, shared, high;
} StickPair;

_Static_assert(sizeof(StickPair) == 3, "Switch stick pair");

uint16_t stick_average(const int16_t samples[STICK_SAMPLES]);
void stick_filter(void);
void stick_update(void);

/* The four axes as the reports take them, and the upper byte of each. */
const uint16_t *stick_axes(void);
const uint8_t *stick_bytes(void);

void stick_load_calibration(void);

#endif
