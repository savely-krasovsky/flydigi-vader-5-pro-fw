#ifndef SI_PROFILE_AXIS_H
#define SI_PROFILE_AXIS_H

#include "apps/gamepad/profile/mapping.h"

#include <stdbool.h>
#include <stdint.h>

enum { AXIS_UP, AXIS_RIGHT, AXIS_DOWN, AXIS_LEFT, AXIS_DIRECTIONS };
enum { RIGHT_DIRECTIONS = 64, LEFT_DIRECTIONS = RIGHT_DIRECTIONS + AXIS_DIRECTIONS };

int16_t axis_magnitude(int16_t x, int16_t y);
int8_t axis_clamp(int16_t value);
int8_t axis_normalize(Mapper *mapper, unsigned index);
unsigned axis_direction(int8_t x, int8_t y);
void axis_curve(int16_t *x, int16_t *y, int16_t magnitude);
bool axis_limit(int ticks, int16_t magnitude, int8_t *x, int8_t *y);

#endif
