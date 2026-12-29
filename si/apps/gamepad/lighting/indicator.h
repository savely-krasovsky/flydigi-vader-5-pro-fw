#ifndef SI_GAMEPAD_INDICATOR_H
#define SI_GAMEPAD_INDICATOR_H

#include <stdbool.h>
#include <stdint.h>

/* What the player lights would show. The applications and the Switch commands
 * choose mode and masks, and the user task moves the light. This model has no
 * such lights. */
typedef struct {
    volatile uint8_t mask;
    volatile uint8_t reverse;
    volatile uint8_t mode;
    volatile uint8_t profile_mask;
} IndicatorState;

/* IndicatorState.profile_mask: one bit for each player light. The Switch
 * sets the bits above them for lights that flash. */
enum {
    LIGHT_FIRST = 1,
    LIGHT_SECOND = 2,
    LIGHT_FIRST_TWO = 3,
    LIGHT_ALL = 15,
    LIGHT_FLASHING = 16
};

/* IndicatorState.mode */
enum { INDICATOR_RUNNING, INDICATOR_PAUSED };

const IndicatorState *indicator_state(void);
void indicator_set_profile_mask(uint8_t value);
void indicator_set_mode(uint8_t value);
void indicator_set_mask(uint8_t value);
void indicator_set_reverse(uint8_t value);

void indicator_refresh(void);
void indicator_advance(void);
bool indicator_paused(void);

#endif
