#include "driver/buttons.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/rtc_gpio.h"

int buttons_trigger(unsigned channel)
{
    enum { INVALID_CHANNEL = -22 };
    if (channel > 1)
        return INVALID_CHANNEL;
    return (p33_read(R3_PR_IN) >> channel) & 1;
}

/* The report is also the physical sampling order. The two trigger
 * switches are on the RTC port and have no low-speed bus address. */
typedef struct {
    Gpio *port;
    unsigned bit;
} ButtonPin;

static const ButtonPin pins[] = {
    [UP] = {GPIO_A, 3},
    [RIGHT] = {GPIO_A, 1},
    [DOWN] = {GPIO_A, 5},
    [LEFT] = {GPIO_A, 6},
    [A] = {GPIO_B, 11},
    [B] = {GPIO_B, 6},
    [SELECT_BUTTON] = {GPIO_B, 2},
    [X] = {GPIO_B, 7},
    [Y] = {GPIO_B, 9},
    [START] = {GPIO_B, 1},
    [LB] = {GPIO_B, 3},
    [RB] = {GPIO_B, 5},
    [LT] = {NULL, 1},
    [RT] = {NULL, 0},
    [LS] = {GPIO_C, 0},
    [RS] = {GPIO_C, 7},
    [C] = {GPIO_A, 12},
    [Z] = {GPIO_B, 4},
    [M1] = {GPIO_A, 13},
    [M2] = {GPIO_A, 0},
    [M3] = {GPIO_A, 7},
    [M4] = {GPIO_C, 6},
    [M5] = {GPIO_C, 1},
    [M6] = {GPIO_B, 8},
    [MENU] = {GPIO_A, 4},
    [MODE] = {GPIO_A, 2},
};

static void input_pullup(Gpio *port, unsigned bit)
{
    unsigned mask = 1u << bit;
    port->pulldown &= ~mask;
    port->pullup |= mask;
    port->direction |= mask;
    port->digital |= mask;
}

void buttons_init(void)
{
    for (unsigned i = UP; i <= RB; i++)
        input_pullup(pins[i].port, pins[i].bit);
    /* Configure PR0 first. Sampling below starts with PR1. */
    for (unsigned i = 0; i < 2; i++) {
        rtc_digital(i, true);
        rtc_pullup(i, true);
        rtc_pulldown_disable(i);
        rtc_input(i);
    }
    for (unsigned i = LS; i <= MODE; i++)
        input_pullup(pins[i].port, pins[i].bit);
}

uint32_t buttons_read(void)
{
    uint32_t mask = 0;
    for (unsigned i = UP; i <= MODE; i++) {
        const ButtonPin *pin = &pins[i];
        bool high =
            pin->port ? (pin->port->input & (1u << pin->bit)) != 0 : buttons_trigger(pin->bit) != 0;
        if (!high)
            mask |= 1u << i;
    }
    return mask;
}

void buttons_power_init(void)
{
    input_pullup(GPIO_A, 8);
    input_pullup(GPIO_A, 9);
    buttons_power();
}

uint8_t buttons_power(void)
{
    /* PA8 takes priority over PA9. Main passes these codes on to the display. */
    if (!(GPIO_A->input & (1u << 8)))
        return 1;
    return GPIO_A->input & (1u << 9) ? 0 : 2;
}
