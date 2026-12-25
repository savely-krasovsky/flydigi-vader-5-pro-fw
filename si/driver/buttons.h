#ifndef SI_BUTTONS_H
#define SI_BUTTONS_H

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
    MODE
} Button;

int buttons_trigger(unsigned channel);
uint32_t buttons_read(void);
uint8_t buttons_power(void);

#endif
