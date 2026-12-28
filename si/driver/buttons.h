#ifndef SI_BUTTONS_H
#define SI_BUTTONS_H

#include "driver/br23.h"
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

typedef struct {
    uint32_t mask;
    uint8_t power;
} ButtonSample;

enum { WAKE_PIN = 1u << 15 };

/* Configure one contact at a time. Each pin needs a fresh read of the
 * port registers shared with the other keys and the display. */
#define BUTTON_INPUT_PULLUP(port, bit)                                                             \
    do {                                                                                           \
        Gpio *const bank = (port);                                                                 \
        const unsigned mask = 1u << (bit);                                                         \
        bank->pulldown &= ~mask;                                                                   \
        bank->pullup |= mask;                                                                      \
        bank->direction |= mask;                                                                   \
        bank->digital |= mask;                                                                     \
    } while (0)

void buttons_init(void);
ButtonSample buttons_read(void);
void buttons_power_init(void);
void buttons_power_off(void);
int buttons_trigger(unsigned channel);
bool buttons_pressed(Button button);

typedef enum { POWER_FIRST = 8, POWER_SECOND = 9 } PowerPin;
bool buttons_power_active(PowerPin pin);

void board_wake_init(void);
bool board_wake_held(void);
bool board_home_released(void);

#endif
