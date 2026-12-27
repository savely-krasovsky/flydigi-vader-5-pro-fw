#include "driver/buttons.h"

/* Both contacts are active low. PA8 has priority over PA9. */

#pragma code_seg(".text.buttons_trigger")
static inline uint8_t buttons_power(void)
{
    uint8_t power = buttons_power_active(POWER_FIRST);
    if (!power && buttons_power_active(POWER_SECOND))
        power = 2;
    return power;
}

static void sample(uint32_t *buttons, Button key)
{
    if (buttons_pressed(key))
        *buttons |= 1u << key;
}

/* Each key samples the live pin. Re-reading a port is intentional. */
ButtonSample buttons_read(void)
{
    uint32_t buttons = 0;
    sample(&buttons, UP);
    sample(&buttons, RIGHT);
    sample(&buttons, DOWN);
    sample(&buttons, LEFT);
    sample(&buttons, A);
    sample(&buttons, B);
    sample(&buttons, SELECT_BUTTON);
    sample(&buttons, X);
    sample(&buttons, Y);
    sample(&buttons, START);
    sample(&buttons, LB);
    sample(&buttons, RB);
    sample(&buttons, LT);
    sample(&buttons, RT);
    sample(&buttons, LS);
    sample(&buttons, RS);
    sample(&buttons, C);
    sample(&buttons, Z);
    sample(&buttons, M1);
    sample(&buttons, M2);
    sample(&buttons, M3);
    sample(&buttons, M4);
    sample(&buttons, M5);
    sample(&buttons, M6);
    sample(&buttons, MENU);
    sample(&buttons, MODE);
    return (ButtonSample){.mask = buttons, .power = buttons_power()};
}

#pragma code_seg()
