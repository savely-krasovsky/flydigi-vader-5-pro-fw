#ifndef SI_DRIVER_RC_CLOCK_H
#define SI_DRIVER_RC_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t enabled;
    bool source;
    uint8_t average;
    uint8_t warmup;
    uint32_t period;
    uint32_t frequency;
    void (*ready)(void);
    uint32_t history[21];
} RcClock;

const RcClock *rc_clock(void);

#endif
