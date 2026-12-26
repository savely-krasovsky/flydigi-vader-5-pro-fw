#include "driver/board_io.h"
#include "driver/br23.h"
#include "driver/buttons.h"
#include "lighting/led.h"
#include "link/board.h"
#include "storage/records.h"
#include "system/timer_clock.h"

enum { WAKE_PIN = 1u << 15, PULSE_PIN = 1u << 14, HOLD_SAMPLES = 18 };

static void wake_pin_init(void)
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

static void pulse(void)
{
    GPIO_A->output |= PULSE_PIN;
    GPIO_A->direction &= ~PULSE_PIN;
    GPIO_A->digital |= PULSE_PIN;
    timer_clock_delay(1);
    GPIO_A->output &= ~PULSE_PIN;
    GPIO_A->direction &= ~PULSE_PIN;
    timer_clock_delay(1);
}

static void release_pin(void)
{
    GPIO_A->pulldown &= ~PULSE_PIN;
    GPIO_A->pullup &= ~PULSE_PIN;
    GPIO_A->direction |= PULSE_PIN;
    GPIO_A->digital |= PULSE_PIN;
}

/* The companion receives Home over SPI. Its local active-low key
 * callback always returns the released level on this board. */
bool board_home_released(void)
{
    return true;
}

void board_io_start(void)
{
    records_load_model();
    led_start();
    wake_pin_init();
    buttons_init();
    buttons_power_init();
    if (GPIO_A->input & WAKE_PIN)
        board.display_enabled = 1;
    else {
        board.display_enabled = 0;
        pulse();
    }
    release_pin();
}
