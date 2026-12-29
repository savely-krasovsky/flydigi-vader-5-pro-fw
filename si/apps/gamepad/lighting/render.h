#ifndef SI_RENDER_H
#define SI_RENDER_H

#include <stdbool.h>

void render_tick(void);

/* Main can take control of the LED strip over the board link. */
bool leds_borrowed(void);

#endif
