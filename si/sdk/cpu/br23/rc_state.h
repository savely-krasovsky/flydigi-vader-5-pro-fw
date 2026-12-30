#ifndef SI_DRIVER_RC_STATE_H
#define SI_DRIVER_RC_STATE_H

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

extern RcClock rc_state;

#endif
