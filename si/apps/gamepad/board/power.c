#include "apps/gamepad/board/power.h"
#include "driver/br23.h"
#include "driver/buttons.h"
#include "driver/gpio.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "driver/rtc_gpio.h"
#include "driver/shutdown.h"
#include "driver/wakeup.h"
#include "system/settings.h"
#include "usb/bus.h"
#include "usb/controller.h"
#include "usb/device.h"

const PowerConfig board_power = {
    .oscillator_hz = CRYSTAL_HZ,
    .startup_us = 0,
    .flags = 0, /* Start both wake timers without registering the scheduler for sleep. */
    .source = SYSTEM_XTAL,
    .delay_scale = 192, /* Loops per microsecond at the initial system clock. */
    .vddiom = VDDIOM_3400_MV,
    .vddiow = VDDIOW_2800_MV,
    .weak_level = 4, /* Until the ADC measures the weak supply. */
};

static WakePin board_pins[] = {
    {0, 0, WAKE_BLUETOOTH, PA(15)},
    {1, 1, WAKE_BLUETOOTH, USB_DP},
};
static const uint8_t wake_policy[] = {WAKE_BLUETOOTH, WAKE_BLUETOOTH};

/* The two board variants point at the same PA15 and D+ configurations. */
static const WakeConfig wake_profiles[2] = {
    {.ports = {[1] = &board_pins[0], [2] = &board_pins[1]},
     .charge = &wake_policy[0],
     .input = &wake_policy[1]},
    {.ports = {[1] = &board_pins[0], [2] = &board_pins[1]},
     .charge = &wake_policy[0],
     .input = &wake_policy[1]},
};

void board_disconnect_usb(void)
{
    usb_disable();
}

void board_trigger_low(void)
{
    rtc_pullup(0, false);
    rtc_pulldown_disable(0);
    rtc_digital(0, true);
    rtc_trigger_low();
}

/* Both USB pins remain digital inputs. Only D+ retains its pull-up. */
static void usb_input(unsigned pin, bool pullup)
{
    enum { DP_INPUT = 1u << 2, DP_PULLDOWN = 1u << 4, DP_PULLUP = 1u << 6, DP_DIGITAL = 1u << 9 };
    unsigned line = pin - USB_DP;
    if (pullup)
        USB_IO |= DP_PULLUP << line;
    else
        USB_IO &= ~(DP_PULLUP << line);
    USB_IO &= ~(DP_PULLDOWN << line);
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    USB_IO |= DP_INPUT << line;
    USB_IO |= DP_DIGITAL << line;
}

/* Isolate a bank with a single read-modify-write per pad register. */
#define BOARD_ISOLATE_PINS(port, mask)                                                             \
    do {                                                                                           \
        Gpio *const bank = (port);                                                                 \
        const unsigned pins = (mask);                                                              \
        bank->direction |= pins;                                                                   \
        bank->pullup &= ~pins;                                                                     \
        bank->pulldown &= ~pins;                                                                   \
        bank->digital &= ~pins;                                                                    \
    } while (0)

static void board_power_off(void)
{
    enum { PB2 = 1u << 2 };
    board_trigger_low();
    rtc_pullup(1, false);
    rtc_pulldown_disable(1);
    rtc_digital(1, false);
    rtc_input(1);

    BOARD_ISOLATE_PINS(GPIO_A, UINT16_MAX);
    /* PB2 is the only pin that retains its pull and input settings. */
    BOARD_ISOLATE_PINS(GPIO_B, UINT16_MAX & ~PB2);
    BOARD_ISOLATE_PINS(GPIO_C, UINT16_MAX);

    usb_input(USB_DP, true);
    usb_input(USB_DM, false);
    buttons_power_off();
}

enum { PA6 = 1u << 6, USB_WAKE = 2 };

/* Port B in sleep: PB2 to PB15 become inputs, and all but PB1 lose their
 * pulls and digital inputs. Both masks go one bit past the port. */
#define SLEEP_INPUTS 0x1fffcu
#define SLEEP_KEPT   0xfffe0002u

static void pa6_low(void)
{
    GPIO_A->direction &= ~PA6;
    GPIO_A->output &= ~PA6;
}

static void board_sleep_enter(unsigned stage)
{
    if (stage == 1) {
        pa6_low();
        return;
    }
    wake_enable(USB_WAKE);
    usb_suspend();
    BOARD_ISOLATE_PINS(GPIO_A, UINT16_MAX);
    /* Preserve PB1. PB0 retains its direction but loses the pulls. */
    GPIO_B->direction |= SLEEP_INPUTS;
    GPIO_B->pullup &= SLEEP_KEPT;
    GPIO_B->pulldown &= SLEEP_KEPT;
    GPIO_B->digital &= SLEEP_KEPT;
    BOARD_ISOLATE_PINS(GPIO_C, UINT16_MAX);
    /* Both sequences target port C. Port D carries the flash signals. */
    BOARD_ISOLATE_PINS(GPIO_C, UINT16_MAX);
}

static void board_sleep_exit(uint32_t usec)
{
    (void)usec;
    GPIO_A->direction &= ~PA6;
    GPIO_A->output |= PA6;
    usb_resume();
}

void board_power_setup(void)
{
    /* The pin that the first wake channel uses to reset the chip. */
    enum { PINR_ENABLE = 1, RESET_PIN = PD(10) };
    power_set_board(board_sleep_enter, board_sleep_exit, board_power_off);
    records_load_settings();
    if (settings_state()->wake_variant == WAKE_ALTERNATE)
        wake_configure(&wake_profiles[0]);
    else
        wake_configure(&wake_profiles[1]);
    if ((p33_read(P3_PINR_CON) & PINR_ENABLE) && p33_read(P3_PORT_SEL10) == RESET_PIN)
        p33_update(P3_PINR_CON, 2, 1, 0);
}
