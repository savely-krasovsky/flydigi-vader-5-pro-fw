#include "io.h"
#include "board_config.h"
#include "driver/br23.h"
#include "buttons.h"
#include "driver/gpio.h"
#include "driver/spi.h"
#include "kernel/timer_clock.h"
#include "lighting/led.h"
#include "link/board.h"
#include "settings/settings.h"

/* SPI2 A drives the LEDs on PB10. PB8 and PB9 read M6 and Y. */
const uint8_t spi_output_only_group[SPI_MAX_HW_NUM] = {[SPI2] = TCFG_HW_SPI2_PORT};

enum { PULSE_PIN = 1u << 14 };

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

static void usb_input(unsigned pin, bool pullup)
{
    gpio_set_pull_up(pin, pullup);
    gpio_set_pull_down(pin, false);
    gpio_input(pin);
    gpio_set_die(pin, true);
}

/* At shutdown the D+ pull-up stays on. Both lines float at startup. */
void board_usb_inputs(bool dp_pullup)
{
    usb_input(USB_DP, dp_pullup);
    usb_input(USB_DM, false);
}

void board_io_start(void)
{
    records_load_model();
    led_start();
    board_wake_init();
    buttons_init();
    buttons_power_init();
    if (board_wake_pressed()) {
        board_set_display(false);
        board_pulse();
    } else
        board_set_display(true);
    board_release_pulse();
}
