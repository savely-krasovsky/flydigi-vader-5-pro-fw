#ifndef SI_MOTION_H
#define SI_MOTION_H

#include <stddef.h>
#include <stdint.h>

enum { MOTION_SAMPLES = 3, MOTION_AXES = 3 };

/* The sixth axis goes straight from the sample to the report history. */
typedef struct {
    int16_t ax, az, gx, ay, gy;
} MotionReading;

typedef struct {
    int16_t accel[MOTION_AXES][MOTION_SAMPLES];
    int16_t gyro[MOTION_AXES][MOTION_SAMPLES];
} MotionHistory;

_Static_assert(sizeof(MotionReading) == 10 && offsetof(MotionReading, ay) == 6, "axis cache");
_Static_assert(sizeof(MotionHistory) == 36 && offsetof(MotionHistory, gyro) == 18, "history");

int motion_push(void);
void motion_pack(uint8_t *report);

const MotionHistory *motion_history(void);

#endif
