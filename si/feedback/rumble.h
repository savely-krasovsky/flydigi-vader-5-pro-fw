#ifndef SI_RUMBLE_H
#define SI_RUMBLE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum { MOTOR_LEFT, MOTOR_RIGHT, MOTOR_COUNT } Motor;

typedef struct {
    uint8_t minimum, maximum;
} MotorRange;

typedef struct {
    uint8_t kick[MOTOR_COUNT];
    uint8_t timeout[MOTOR_COUNT];
    uint8_t request[MOTOR_COUNT];
    uint8_t profile;
    MotorRange range[MOTOR_COUNT];
    uint8_t quiet[MOTOR_COUNT];
} Rumble;

typedef struct {
    uint8_t active;
    uint8_t reserved[3];
} MotorLatch;

_Static_assert(sizeof(MotorRange) == 2 && offsetof(MotorRange, maximum) == 1 &&
                   sizeof(MotorLatch) == 4 && offsetof(MotorLatch, active) == 0,
               "motor range and latch");
_Static_assert(sizeof(Rumble) == 13 && offsetof(Rumble, kick) == 0 &&
                   offsetof(Rumble, timeout) == 2 && offsetof(Rumble, request) == 4 &&
                   offsetof(Rumble, profile) == 6 && offsetof(Rumble, range) == 7 &&
                   offsetof(Rumble, quiet) == 11,
               "rumble state");

enum { RUMBLE_LOW = 96, RUMBLE_MEDIUM = 144, RUMBLE_DEFAULT = 184, RUMBLE_HIGH = 224 };

bool rumble_left_level(uint8_t profile, unsigned amplitude, uint8_t *level);
bool rumble_right_level(uint8_t profile, unsigned amplitude, uint8_t *level);

uint8_t rumble_level(Motor side, unsigned amplitude);
unsigned rumble_update(unsigned left, unsigned right);
unsigned rumble_override(unsigned amplitude);
void rumble_expire_override(MotorLatch *override);
void rumble_tick(void);

#endif
