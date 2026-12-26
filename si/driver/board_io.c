#include "driver/board_io.h"
#include "driver/br23.h"
#include "driver/buttons.h"
#include "lighting/led.h"
#include "reconstruction/startup.h"
#include "storage/records.h"
#include "reconstruction/ram.h"
#include "system/timer_clock.h"

void buttons_power_init(void)
{
    BUTTON_INPUT_PULLUP(GPIO_A, POWER_FIRST);
    BUTTON_INPUT_PULLUP(GPIO_A, POWER_SECOND);
    /* Like the report path, sample PA9 only when PA8 is inactive. */
    if (GPIO_A->input & (1u << POWER_FIRST))
        (void)GPIO_A->input;
}

enum { PULSE_PIN = 1u << 14 };

/* Timer 1 decrements the shared countdown. PA14 stays at each level
 * until the next tick. */
void timer_clock_delay(unsigned ticks)
{
    controller.countdown = ticks;
    while (controller.countdown) {
    }
}

void board_pulse(void)
{
    GPIO_A->output |= PULSE_PIN;
    GPIO_A->direction &= ~PULSE_PIN;
    GPIO_A->digital |= PULSE_PIN;
    timer_clock_delay(1);
    GPIO_A->output &= ~PULSE_PIN;
    GPIO_A->direction &= ~PULSE_PIN;
    timer_clock_delay(1);
}

void board_release_pulse(void)
{
    GPIO_A->pulldown &= ~PULSE_PIN;
    GPIO_A->pullup &= ~PULSE_PIN;
    GPIO_A->direction |= PULSE_PIN;
    GPIO_A->digital |= PULSE_PIN;
}

void board_io_start(void)
{
    records_load_model();
    led_start();
    board_wake_init();
    buttons_init();
    buttons_power_init();
    if (!(GPIO_A->input & WAKE_PIN)) {
        startup.board.display_enabled = 0;
        board_pulse();
    } else
        startup.board.display_enabled = 1;
    board_release_pulse();
}
