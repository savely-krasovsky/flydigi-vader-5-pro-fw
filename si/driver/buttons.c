#include "driver/buttons.h"
#include "driver/br23.h"
#include "driver/board_io.h"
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

static inline void init_key(Button button)
{
    input_pullup(pins[button].port, pins[button].bit);
}

static inline void init_trigger(unsigned channel)
{
    rtc_digital(channel, true);
    rtc_pullup(channel, true);
    rtc_pulldown_disable(channel);
    rtc_input(channel);
}

void buttons_init(void)
{
    init_key(UP);
    init_key(RIGHT);
    init_key(DOWN);
    init_key(LEFT);
    init_key(A);
    init_key(B);
    init_key(SELECT_BUTTON);
    init_key(X);
    init_key(Y);
    init_key(START);
    init_key(LB);
    init_key(RB);
    /* Configure PR0 first. Sampling starts with PR1. */
    init_trigger(0);
    init_trigger(1);
    init_key(LS);
    init_key(RS);
    init_key(C);
    init_key(Z);
    init_key(M1);
    init_key(M2);
    init_key(M3);
    init_key(M4);
    init_key(M5);
    init_key(M6);
    init_key(MENU);
    init_key(MODE);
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

static inline void switch_low(unsigned mask)
{
    GPIO_A->pulldown &= ~mask;
    GPIO_A->pullup &= ~mask;
    GPIO_A->output &= ~mask;
    GPIO_A->direction &= ~mask;
    GPIO_A->digital |= mask;
}

void buttons_power_off(void)
{
    switch_low(1u << 8);
    switch_low(1u << 9);
}

enum { HOLD_SAMPLES = 18 };

void board_wake_init(void)
{
    GPIO_A->pulldown &= ~WAKE_PIN;
    GPIO_A->pullup &= ~WAKE_PIN;
    GPIO_A->direction |= WAKE_PIN;
    GPIO_A->digital |= WAKE_PIN;
}

static uint8_t wake_samples;

bool board_wake_held(void)
{
    if (GPIO_A->input & WAKE_PIN) {
        wake_samples = 0;
        return false;
    }
    if (wake_samples < HOLD_SAMPLES - 1) {
        wake_samples++;
        return false;
    }
    wake_samples = 0;
    return true;
}

/* The companion receives Home over SPI. Its local active-low key
 * callback always returns the released level on this board. */
bool board_home_released(void)
{
    return true;
}
