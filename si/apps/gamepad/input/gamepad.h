#ifndef SI_GAMEPAD_H
#define SI_GAMEPAD_H

#include "apps/gamepad/input/stick.h"
#include <stdint.h>

/* Button positions in the SI gamepad state, after Main's mapping. */
typedef enum {
    PAD_Y,
    PAD_B,
    PAD_A,
    PAD_X,
    PAD_LB,
    PAD_RB,
    PAD_LT,
    PAD_RT,
    PAD_SELECT,
    PAD_START,
    PAD_LS,
    PAD_RS,
    PAD_LEFT,
    PAD_DOWN,
    PAD_RIGHT,
    PAD_UP,
    PAD_HOME,
    PAD_MENU
} PadButton;

/* PadInput.hat: the directions go clockwise from up. */
enum { HAT_POINTS = 8, HAT_NEUTRAL = 15 };

typedef struct {
    volatile uint32_t buttons;
    uint8_t hat;
    volatile uint8_t lt;
    volatile uint8_t rt;
    uint16_t axes[STICK_AXES];
    uint8_t stick_bytes[STICK_AXES];
} PadInput;

const PadInput *gamepad_state(void);
void gamepad_set_hat(uint8_t value);

void gamepad_sample(void);
void gamepad_feedback(void);

void gamepad_clear_buttons(void);

#endif
