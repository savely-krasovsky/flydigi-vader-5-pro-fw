#include "buttons.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "driver/rtc_gpio.h"
#include <stddef.h>

enum { WAKE_PIN = 1u << 15 };

/* The keys are sampled in the order of the report. The two trigger switches
 * are on the RTC port, which has no address on the bus. */
typedef struct {
    JL_PORT_FLASH_TypeDef *port;
    unsigned bit;
} ButtonPin;

static const ButtonPin pins[] = {
    [UP] = {JL_PORTA, 3},
    [RIGHT] = {JL_PORTA, 1},
    [DOWN] = {JL_PORTA, 5},
    [LEFT] = {JL_PORTA, 6},
    [A] = {JL_PORTB, 11},
    [B] = {JL_PORTB, 6},
    [SELECT_BUTTON] = {JL_PORTB, 2},
    [X] = {JL_PORTB, 7},
    [Y] = {JL_PORTB, 9},
    [START] = {JL_PORTB, 1},
    [LB] = {JL_PORTB, 3},
    [RB] = {JL_PORTB, 5},
    [LT] = {NULL, 1},
    [RT] = {NULL, 0},
    [LS] = {JL_PORTC, 0},
    [RS] = {JL_PORTC, 7},
    [C] = {JL_PORTA, 12},
    [Z] = {JL_PORTB, 4},
    [M1] = {JL_PORTA, 13},
    [M2] = {JL_PORTA, 0},
    [M3] = {JL_PORTA, 7},
    [M4] = {JL_PORTC, 6},
    [M5] = {JL_PORTC, 1},
    [M6] = {JL_PORTB, 8},
    [MENU] = {JL_PORTA, 4},
    [MODE] = {JL_PORTA, 2},
};

/* Each contact needs fresh reads of the registers shared with the other
 * keys and the display. */
static inline void input_pullup(JL_PORT_FLASH_TypeDef *bank, unsigned bit)
{
    unsigned mask = 1u << bit;
    bank->PD &= ~mask;
    bank->PU |= mask;
    bank->DIR |= mask;
    bank->DIE |= mask;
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
    for (Button key = UP; key <= MODE; key++) {
        if (key == LT) {
            /* Configure PR0 first. Sampling starts with PR1. */
            init_trigger(0);
            init_trigger(1);
        } else if (key != RT) {
            input_pullup(pins[key].port, pins[key].bit);
        }
    }
}

bool buttons_pressed(Button button)
{
    if (button > MODE)
        return false;
    const ButtonPin *pin = &pins[button];
    if (!pin->port)
        return !buttons_trigger(pin->bit);
    return !(pin->port->IN & (1u << pin->bit));
}

bool buttons_power_active(PowerPin pin)
{
    return !(JL_PORTA->IN & (1u << pin));
}

/* Samples with the key down before the board wakes. */
enum { HOLD_SAMPLES = 18 };

void board_wake_init(void)
{
    JL_PORTA->PD &= ~WAKE_PIN;
    JL_PORTA->PU &= ~WAKE_PIN;
    JL_PORTA->DIR |= WAKE_PIN;
    JL_PORTA->DIE |= WAKE_PIN;
}

bool board_wake_pressed(void)
{
    return !(JL_PORTA->IN & WAKE_PIN);
}

static uint8_t wake_samples;

bool board_wake_held(void)
{
    bool held = false;
    if (board_wake_pressed()) {
        if (wake_samples++ >= HOLD_SAMPLES - 1) {
            wake_samples = 0;
            held = true;
        }
    } else {
        wake_samples = 0;
    }
    return held;
}

/* The companion receives Home over SPI. Its local active-low key
 * callback always returns the released level on this board. */
bool board_home_released(void)
{
    return true;
}

void buttons_power_init(void)
{
    input_pullup(JL_PORTA, POWER_FIRST);
    input_pullup(JL_PORTA, POWER_SECOND);
    /* Like the report path, sample PA9 only when PA8 is inactive. */
    if (JL_PORTA->IN & (1u << POWER_FIRST))
        (void)JL_PORTA->IN;
}

static inline void switch_low(unsigned mask)
{
    JL_PORTA->PD &= ~mask;
    JL_PORTA->PU &= ~mask;
    JL_PORTA->OUT &= ~mask;
    JL_PORTA->DIR &= ~mask;
    JL_PORTA->DIE |= mask;
}

void buttons_power_off(void)
{
    switch_low(1u << POWER_FIRST);
    switch_low(1u << POWER_SECOND);
}

/* Both contacts are active low. PA8 has priority over PA9. */
static inline uint8_t buttons_power(void)
{
    if (buttons_power_active(POWER_FIRST))
        return 1;
    return buttons_power_active(POWER_SECOND) ? 2 : 0;
}

/* Each key samples the live pin. Re-reading a port is intentional. */
ButtonSample buttons_read(void)
{
    uint32_t buttons = 0;
    for (Button key = UP; key <= MODE; key++)
        if (buttons_pressed(key))
            buttons |= 1u << key;
    return (ButtonSample){.mask = buttons, .power = buttons_power()};
}

int buttons_trigger(unsigned channel)
{
    enum { INVALID_CHANNEL = -22 };
    if (channel > 1)
        return INVALID_CHANNEL;
    return (p33_rx_1byte(R3_PR_IN) >> channel) & 1;
}
