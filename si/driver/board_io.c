#include "driver/board_io.h"
#include "driver/br23.h"
#include "driver/buttons.h"
#include "lighting/led.h"
#include "link/board.h"
#include "storage/records.h"
#include "reconstruction/ram.h"
#include "system/timer_clock.h"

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
    if (GPIO_A->input & WAKE_PIN)
        board.display_enabled = 1;
    else {
        board.display_enabled = 0;
        board_pulse();
    }
    board_release_pulse();
}
