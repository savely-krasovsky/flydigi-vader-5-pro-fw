#ifndef SI_BUTTONS_H
#define SI_BUTTONS_H

#include <stdbool.h>
#include <stdint.h>

/* Button positions in Main's input report, in sampling order. */
typedef enum {
    UP,
    RIGHT,
    DOWN,
    LEFT,
    A,
    B,
    SELECT_BUTTON,
    X,
    Y,
    START,
    LB,
    RB,
    LT,
    RT,
    LS,
    RS,
    C,
    Z,
    M1,
    M2,
    M3,
    M4,
    M5,
    M6,
    MENU,
    MODE,
    BACK,
    HOME
} Button;

void buttons_init(void);
void buttons_power_init(void);
void buttons_power_off(void);
int buttons_trigger(unsigned channel);
bool buttons_pressed(Button button);

typedef enum { POWER_FIRST = 8, POWER_SECOND = 9 } PowerPin;
bool buttons_power_active(PowerPin pin);

/* Both contacts are active low. PA8 has priority over PA9. */
static inline uint8_t buttons_power(void)
{
    if (buttons_power_active(POWER_FIRST))
        return 1;
    return buttons_power_active(POWER_SECOND) ? 2 : 0;
}

#endif
