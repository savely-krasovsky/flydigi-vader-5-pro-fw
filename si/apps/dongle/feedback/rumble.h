#ifndef SI_RUMBLE_H
#define SI_RUMBLE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { MOTOR_LEFT, MOTOR_RIGHT, MOTOR_COUNT } Motor;

bool rumble_left_level(uint8_t profile, unsigned amplitude, uint8_t *level);
bool rumble_right_level(uint8_t profile, unsigned amplitude, uint8_t *level);

uint8_t rumble_level(Motor side, unsigned amplitude);
unsigned rumble_update(unsigned left, unsigned right);
unsigned rumble_override(unsigned amplitude);
void rumble_tick(void);

/* The level each motor runs at. */
uint8_t rumble_motor(Motor side);
void rumble_set_motor(Motor side, uint8_t level);
uint8_t rumble_overridden(void);
void rumble_set_timeout(Motor side, uint8_t ticks);
/* Keep a motor of the console running while its packets arrive. */
void rumble_extend(Motor motor);
void rumble_reset(void);

#endif
