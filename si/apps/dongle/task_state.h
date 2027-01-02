#ifndef SI_GAMEPAD_TASK_STATE_H
#define SI_GAMEPAD_TASK_STATE_H

#include <stdint.h>

/* What the user task keeps of the wait for a host. The Bluetooth task and
 * the commands of Main write to it. */
typedef struct {
    volatile uint8_t indicator_period;
    volatile uint8_t service_requested;
    uint16_t service_time;
    uint16_t mode_delay;
    uint8_t stopping;
} TaskState;

const TaskState *task_state(void);
void task_set_indicator_period(uint8_t value);
void task_set_service_requested(uint8_t value);
void task_set_service_time(uint16_t value);
void task_set_mode_delay(uint16_t value);

/* Counts one more tick of the mode delay and returns the count. */
uint16_t task_count_mode_delay(void);

#endif
