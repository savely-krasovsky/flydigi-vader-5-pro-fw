#include "power.h"
#include "io.h"
#include "board_config.h"
#include "driver/br23.h"
#include "buttons.h"
#include "driver/clock.h"
#include "driver/gpio.h"
#include "driver/p33.h"
#include "driver/power.h"
#include "driver/cpu/br23/asm/rtc.h"
#include "driver/shutdown.h"
#include "driver/usb.h"
#include "driver/wakeup.h"
#include "settings/settings.h"
#include "usb/bus.h"

const ClockConfig board_clocks = {
    .crystal_hz = TCFG_CLOCK_OSC_HZ,
    .system_hz = TCFG_CLOCK_SYS_HZ,
};

const PowerConfig board_power = {
    .oscillator_hz = TCFG_CLOCK_OSC_HZ,
    .startup_us = 0,
    /* Start both wake timers without registering the scheduler for sleep. */
    .flags = TCFG_LOWPOWER_LOWPOWER_SEL,
    .source = TCFG_LOWPOWER_OSC_TYPE,
    .delay_scale = TCFG_CLOCK_SYS_HZ / 1000000,
    .vddiom = TCFG_LOWPOWER_VDDIOM_LEVEL,
    .vddiow = TCFG_LOWPOWER_VDDIOW_LEVEL,
    .weak_level = 4, /* Until the ADC measures the weak supply. */
};

static WakePin board_pins[] = {
    {0, 0, BLUETOOTH_RESUME, PA(15)},
    {1, 1, BLUETOOTH_RESUME, USB_DP},
};
static const uint8_t wake_policy[] = {BLUETOOTH_RESUME, BLUETOOTH_RESUME};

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
    enum { TRIGGER_PIN = 0 };
    rtc_port_pr_pu(TRIGGER_PIN, false);
    rtc_port_pr_pd(TRIGGER_PIN, false);
    rtc_port_pr_die(TRIGGER_PIN, true);
    rtc_port_pr_out(TRIGGER_PIN, false);
}

/* Isolate a bank with a single read-modify-write per pad register. */
#define BOARD_ISOLATE_PINS(port, mask)                                                             \
    do {                                                                                           \
        JL_PORT_FLASH_TypeDef *const bank = (port);                                                \
        const unsigned pins = (mask);                                                              \
        bank->DIR |= pins;                                                                         \
        bank->PU &= ~pins;                                                                         \
        bank->PD &= ~pins;                                                                         \
        bank->DIE &= ~pins;                                                                        \
    } while (0)

static void board_power_off(void)
{
    enum { PB2 = 1u << 2 };
    board_trigger_low();
    rtc_port_pr_pu(1, false);
    rtc_port_pr_pd(1, false);
    rtc_port_pr_die(1, false);
    rtc_port_pr_in(1);

    BOARD_ISOLATE_PINS(JL_PORTA, UINT16_MAX);
    /* PB2 is the only pin that retains its pull and input settings. */
    BOARD_ISOLATE_PINS(JL_PORTB, UINT16_MAX & ~PB2);
    BOARD_ISOLATE_PINS(JL_PORTC, UINT16_MAX);

    board_usb_inputs(true);
    buttons_power_off();
}

enum { PA6 = 1u << 6, USB_WAKE = 2 };

/* Port B in sleep: PB2 to PB15 become inputs, and all but PB1 lose their
 * pulls and digital inputs. Both masks go one bit past the port. */
#define SLEEP_INPUTS 0x1fffcu
#define SLEEP_KEPT   0xfffe0002u

static void pa6_low(void)
{
    JL_PORTA->DIR &= ~PA6;
    JL_PORTA->OUT &= ~PA6;
}

static void board_sleep_enter(unsigned stage)
{
    if (stage == 1) {
        pa6_low();
        return;
    }
    power_wakeup_index_enable(USB_WAKE);
    usb_suspend();
    BOARD_ISOLATE_PINS(JL_PORTA, UINT16_MAX);
    /* Preserve PB1. PB0 retains its direction but loses the pulls. */
    JL_PORTB->DIR |= SLEEP_INPUTS;
    JL_PORTB->PU &= SLEEP_KEPT;
    JL_PORTB->PD &= SLEEP_KEPT;
    JL_PORTB->DIE &= SLEEP_KEPT;
    BOARD_ISOLATE_PINS(JL_PORTC, UINT16_MAX);
    /* Both sequences target port C. Port D carries the flash signals. */
    BOARD_ISOLATE_PINS(JL_PORTC, UINT16_MAX);
}

static void board_sleep_exit(uint32_t usec)
{
    (void)usec;
    JL_PORTA->DIR &= ~PA6;
    JL_PORTA->OUT |= PA6;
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
    if ((p33_rx_1byte(P3_PINR_CON) & PINR_ENABLE) && p33_rx_1byte(P3_PORT_SEL10) == RESET_PIN)
        P33_CON_SET(P3_PINR_CON, 2, 1, 0);
}
