#ifndef SI_GAMEPAD_H
#define SI_GAMEPAD_H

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

void gamepad_sample(void);
void gamepad_feedback(void);
void gamepad_service(void);

#endif
