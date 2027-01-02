#ifndef SI_ANIMATION_H
#define SI_ANIMATION_H

#include "lighting/patterns.h"
#include <stdbool.h>

typedef enum { ANIMATION_LOOP, ANIMATION_ONCE } AnimationMode;

/* The display and player validate the byte stored in the active bank. */
static inline bool animation_bank_valid(uint8_t bank)
{
    return bank < BANK_COUNT;
}

void animation_select(AnimationBank bank, AnimationMode mode);
void animation_loop(AnimationBank bank);

unsigned animation_bank(void);

/* Draw the next tick of the animation on the strip. */
void render_tick(void);

/* Provided by link/: whether a command of Main draws on the strip itself. */
bool leds_borrowed(void);

#endif
