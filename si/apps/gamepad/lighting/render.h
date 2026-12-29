#ifndef SI_RENDER_H
#define SI_RENDER_H

#include <stdbool.h>

void render_tick(void);

/* Provided by apps/gamepad/link/: whether a command of Main draws on the strip itself. */
bool leds_borrowed(void);

#endif
