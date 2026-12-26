#include "driver/buttons.h"
#include "driver/br23.h"
#include "driver/p33.h"

int buttons_trigger(unsigned channel)
{
    enum { INVALID_CHANNEL = -22 };
    if (channel > 1)
        return INVALID_CHANNEL;
    return (p33_read(R3_PR_IN) >> channel) & 1;
}

static uint32_t pressed(Gpio *port, unsigned pin, Button button)
{
    return port->input & (1u << pin) ? 0 : 1u << button;
}

uint32_t buttons_read(void)
{
    /* Active low. Read every pin in turn, including separate reads on a
     * shared port. The two trigger switches are on the RTC port. */
    uint32_t mask = pressed(GPIO_A, 3, UP);
    mask |= pressed(GPIO_A, 1, RIGHT);
    mask |= pressed(GPIO_A, 5, DOWN);
    mask |= pressed(GPIO_A, 6, LEFT);
    mask |= pressed(GPIO_B, 11, A);
    mask |= pressed(GPIO_B, 6, B);
    mask |= pressed(GPIO_B, 2, SELECT_BUTTON);
    mask |= pressed(GPIO_B, 7, X);
    mask |= pressed(GPIO_B, 9, Y);
    mask |= pressed(GPIO_B, 1, START);
    mask |= pressed(GPIO_B, 3, LB);
    mask |= pressed(GPIO_B, 5, RB);
    if (!buttons_trigger(1))
        mask |= 1u << LT;
    if (!buttons_trigger(0))
        mask |= 1u << RT;
    mask |= pressed(GPIO_C, 0, LS);
    mask |= pressed(GPIO_C, 7, RS);
    mask |= pressed(GPIO_A, 12, C);
    mask |= pressed(GPIO_B, 4, Z);
    mask |= pressed(GPIO_A, 13, M1);
    mask |= pressed(GPIO_A, 0, M2);
    mask |= pressed(GPIO_A, 7, M3);
    mask |= pressed(GPIO_C, 6, M4);
    mask |= pressed(GPIO_C, 1, M5);
    mask |= pressed(GPIO_B, 8, M6);
    mask |= pressed(GPIO_A, 4, MENU);
    mask |= pressed(GPIO_A, 2, MODE);
    return mask;
}

uint8_t buttons_power(void)
{
    /* PA8 takes priority over PA9. Main passes these codes on to the display. */
    if (!(GPIO_A->input & (1u << 8)))
        return 1;
    return GPIO_A->input & (1u << 9) ? 0 : 2;
}
