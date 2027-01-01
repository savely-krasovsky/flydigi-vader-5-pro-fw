#include "buttons.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/rtc.h"
#include <stddef.h>

enum { WAKE_PIN = 1u << 15 };

/* The keys in the order of the report: a pin of a port, or for the two
 * trigger switches a channel of the RTC port, which has no address on the
 * bus. */
#define BUTTON_PINS(PORT, TRIGGER)                                                                 \
    PORT(UP, JL_PORTA, 3)                                                                          \
    PORT(RIGHT, JL_PORTA, 1)                                                                       \
    PORT(DOWN, JL_PORTA, 5)                                                                        \
    PORT(LEFT, JL_PORTA, 6)                                                                        \
    PORT(A, JL_PORTB, 11)                                                                          \
    PORT(B, JL_PORTB, 6)                                                                           \
    PORT(SELECT_BUTTON, JL_PORTB, 2)                                                               \
    PORT(X, JL_PORTB, 7)                                                                           \
    PORT(Y, JL_PORTB, 9)                                                                           \
    PORT(START, JL_PORTB, 1)                                                                       \
    PORT(LB, JL_PORTB, 3)                                                                          \
    PORT(RB, JL_PORTB, 5)                                                                          \
    TRIGGER(LT, 1)                                                                                 \
    TRIGGER(RT, 0)                                                                                 \
    PORT(LS, JL_PORTC, 0)                                                                          \
    PORT(RS, JL_PORTC, 7)                                                                          \
    PORT(C, JL_PORTA, 12)                                                                          \
    PORT(Z, JL_PORTB, 4)                                                                           \
    PORT(M1, JL_PORTA, 13)                                                                         \
    PORT(M2, JL_PORTA, 0)                                                                          \
    PORT(M3, JL_PORTA, 7)                                                                          \
    PORT(M4, JL_PORTC, 6)                                                                          \
    PORT(M5, JL_PORTC, 1)                                                                          \
    PORT(M6, JL_PORTB, 8)                                                                          \
    PORT(MENU, JL_PORTA, 4)                                                                        \
    PORT(MODE, JL_PORTA, 2)

typedef struct {
    JL_PORT_FLASH_TypeDef *port;
    unsigned bit;
} ButtonPin;

#define PIN_OF_PORT(key, bank, pin)  [key] = {bank, pin},
#define PIN_OF_TRIGGER(key, channel) [key] = {NULL, channel},
static const ButtonPin pins[] = {BUTTON_PINS(PIN_OF_PORT, PIN_OF_TRIGGER)};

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

static inline void init_trigger(uint8_t channel)
{
    rtc_port_pr_die(channel, true);
    rtc_port_pr_pu(channel, true);
    rtc_port_pr_pd(channel, false);
    rtc_port_pr_in(channel);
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
        return !rtc_port_pr_read(pin->bit);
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

/* Each key samples the live pin. Re-reading a port is intentional. The
 * samples are written out one after another, without a loop or a call: the
 * chip-select interrupt builds the report from them, and Main starts to
 * clock it out a fixed time after chip select. */
#define SAMPLE_PORT(key, bank, pin)                                                                \
    if (!((bank)->IN & (1u << (pin))))                                                             \
        buttons |= 1u << (key);
#define SAMPLE_TRIGGER(key, channel)                                                               \
    if (!rtc_port_pr_read(channel))                                                                \
        buttons |= 1u << (key);

ButtonSample buttons_read(void)
{
    uint32_t buttons = 0;
    BUTTON_PINS(SAMPLE_PORT, SAMPLE_TRIGGER)
    return (ButtonSample){.mask = buttons, .power = buttons_power()};
}
