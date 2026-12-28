#ifndef SI_CONTROL_TASK_STATE_H
#define SI_CONTROL_TASK_STATE_H

#include <stdint.h>

typedef struct {
    volatile uint8_t indicator_period;
    volatile uint8_t service_requested;
    uint16_t service_time;
    uint16_t mode_delay;
    uint8_t stopping;
} TaskState;

extern TaskState task_state;

#endif
