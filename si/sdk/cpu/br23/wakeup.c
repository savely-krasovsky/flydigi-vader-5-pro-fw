#include "driver/wakeup.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "cpu/br23/usb_pad.h"
#include "cpu/br23/wake_source.h"
#include "cpu/br23/wakeup_state.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"

/* The channels that may wake the chip, a bit for each. */
static uint8_t wake_mask = 0xff;

enum { PORT_FILTER = 7u << 0 };

const WakeConfig *active_wake;
WakePin wake_pins[WAKE_CHANNELS];
uint8_t charge_attributes, input_attributes;

/* Unassigned channels leave the register selector at zero. The USB
 * and auxiliary pads share the upper positions in bank D. */
static void route_wake(uint8_t index, uint8_t port, uint8_t bit)
{
    enum { PORT_SELECT = 0x3f };
    unsigned reg = index < WAKE_CHANNELS ? P3_PORT_SEL10 + index : 0;
    unsigned bank = 0;
    switch (port) {
        case PB(0):
            bank = PB(0);
            break;
        case PC(0):
            bank = PC(0);
            break;
        case PD(0):
        case USB_DP:
        case WAKE_LDO_INPUT:
            bank = PD(0);
            break;
        default:
            break;
    }
    P33_CON_SET(reg, P33_FIELD(PORT_SELECT), bank | bit);
}

static void select_edge(unsigned index, bool falling)
{
    if (falling)
        p33_or_1byte(P3_WKUP_EDGE, 1u << index);
    else
        p33_and_1byte(P3_WKUP_EDGE, ~(1u << index));
}

static JL_PORT_FLASH_TypeDef *wake_port(uint8_t number)
{
    static JL_PORT_FLASH_TypeDef *const ports[] = {JL_PORTA, JL_PORTB, JL_PORTC, JL_PORTD};
    static const uint8_t pins[] = {16, 12, 8, 5};
    unsigned bank = number / PINS_PER_PORT;
    if (bank >= sizeof pins)
        return NULL;
    if (number % PINS_PER_PORT >= pins[bank])
        wake_pin_fault();
    return ports[bank];
}

static void configure_gpio_wake(uint8_t index, const WakePin *pin)
{
    unsigned number = wake_pins[index].pin;
    unsigned bit = number % PINS_PER_PORT;
    JL_PORT_FLASH_TypeDef *port = wake_port(number);
    if (!port)
        return;
    uint32_t mask = 1u << bit;
    port->DIR |= mask;
    port->DIEH |= mask;
    /* Read the pull and the edge of the caller again: the input is on now. */
    uint8_t pull = pin->pull;
    bool falling = pin->falling;
    if (pull && falling) {
        port->PU |= mask;
        port->PD &= ~mask;
    } else if (pull) {
        port->PU &= ~mask;
        port->PD |= mask;
    }
    select_edge(index, falling);
    wake_clear(index);
    wake_enable_pin(index);
    p33_or_1byte(P3_WKUP_FLEN, 1u << index);
    route_wake(index, number - bit, bit);
    P33_CON_SET(P3_PORT_FLT, P33_FIELD(PORT_FILTER), PORT_FILTER);
}

/* The USB pair uses the high-threshold inputs for wake, as do the GPIO banks. */
static void usb_wake_input(unsigned pin, bool falling)
{
    USB_PAD_SET(pin, DPDIEH, true);
    USB_PAD_SET(pin, DPIE, true);
    USB_PAD_SET(pin, DPPU, falling);
    USB_PAD_SET(pin, DPPD, !falling);
}

/* These pads have no port. Bank D has lines for them past its own pins. */
static void configure_pad_wake(uint8_t index, uint8_t number, bool falling)
{
    enum { USB_DP_LINE = 8, USB_DM_LINE, LDO_INPUT_LINE, AUX_INPUT_LINE };
    unsigned line;
    switch (number) {
        case USB_DP:
            line = USB_DP_LINE;
            break;
        case USB_DM:
            line = USB_DM_LINE;
            break;
        case WAKE_LDO_INPUT:
            line = LDO_INPUT_LINE;
            break;
        case WAKE_AUX_INPUT:
            line = AUX_INPUT_LINE;
            break;
        default:
            wake_pin_fault();
            line = 0;
            break;
    }
    if (line == USB_DP_LINE || line == USB_DM_LINE)
        usb_wake_input(number, falling);
    if (line)
        select_edge(index, falling);
    wake_clear(index);
    wake_enable_pin(index);
    route_wake(index, USB_DP, line);
}

void wake_pin_configure(uint8_t index, const WakePin *pin)
{
    WakePin *saved = &wake_pins[index];
    saved->pull = pin->pull;
    uint8_t falling = pin->falling;
    saved->falling = falling;
    saved->attributes = pin->attributes;
    uint8_t number = pin->pin;
    saved->pin = number;

    if (number < FIRST_RTC_PIN)
        configure_gpio_wake(index, pin);
    else
        configure_pad_wake(index, number, falling);
}

/* JL_P33->RTC_CON. The purpose of the three other sources is not known. */
enum { RTC_PENDING = 1u << 0, RTC_IRQ = 1u << 4, OTHER_PENDING = 5, OTHER_CLEAR = 13, OTHERS = 3 };

void wake_pins_configure(const WakeConfig *config)
{
    for (unsigned i = 0; i < WAKE_CHANNELS; i++)
        if (config->ports[i] && (wake_mask & (1u << i)))
            wake_pin_configure(i, config->ports[i]);
    JL_P33->RTC_CON |= RTC_IRQ;
}

/* R3_WKUP_SRC */
enum {
    RTC_ALARM = 1u << 0,
    RTC_RESET = 1u << 1,
    RTC_PAD = 1u << 3,
    RTC_256HZ = 1u << 4,
    RTC_64HZ = 1u << 5,
    RTC_2HZ = 1u << 6,
    RTC_1HZ = 1u << 7
};

static void acknowledge_rtc(void)
{
    enum { ALARM_ENABLE = 1u << 0, RESET_CLEAR = 1u << 6 };
    /* R3_TIME_CPND */
    enum { CLEAR_256HZ = 1u << 0, CLEAR_64HZ = 1u << 1, CLEAR_2HZ = 1u << 2, CLEAR_1HZ = 1u << 3 };
    uint8_t source = p33_rx_1byte(R3_WKUP_SRC);
    if (source & RTC_ALARM)
        p33_tx_1byte(R3_ALM_CON, p33_rx_1byte(R3_ALM_CON) & (uint8_t)~ALARM_ENABLE);
    if (source & RTC_RESET)
        P33_CON_SET(R3_RST_CON, P33_FIELD(RESET_CLEAR), 1);
    if (source & RTC_PAD) {
        /* NOLINTNEXTLINE(clang-analyzer-core.NullDereference): address 0 is RAM */
        uint8_t pin = RTC_WAKE_SELECTOR;
        if (pin < 2)
            p33_tx_1byte(P3_WKUP_CPND, p33_rx_1byte(P3_WKUP_PND) | (1u << pin));
    }
    if (source & RTC_256HZ)
        P33_CON_SET(R3_TIME_CPND, P33_FIELD(CLEAR_256HZ), 1);
    if (source & RTC_64HZ)
        P33_CON_SET(R3_TIME_CPND, P33_FIELD(CLEAR_64HZ), 1);
    if (source & RTC_2HZ)
        P33_CON_SET(R3_TIME_CPND, P33_FIELD(CLEAR_2HZ), 1);
    if (source & RTC_1HZ)
        P33_CON_SET(R3_TIME_CPND, P33_FIELD(CLEAR_1HZ), 1);
}

static INTERRUPT void wake_irq(void)
{
    if (JL_P33->RTC_CON & RTC_PENDING) {
        power_wakeup_exit();
        acknowledge_rtc();
    }
    for (unsigned i = 0; i < OTHERS; i++)
        if (JL_P33->RTC_CON & (1u << (OTHER_PENDING + i)))
            JL_P33->RTC_CON |= 1u << (OTHER_CLEAR + i);
}

void wake_configure(const WakeConfig *config)
{
    active_wake = config;
    p33_rx_1byte(P3_WKUP_SRC);
    p33_rx_1byte(P3_WKUP_PND);
    p33_tx_1byte(P3_ANA_LAT, 0);
    wake_pins_configure(config);
    input_attributes = *config->input;
    charge_attributes = *config->charge;
    JL_P33->RTC_CON |= RTC_IRQ;
    request_irq(IRQ_RTC_WDT_IDX, 1, wake_irq, 0);
}

void wake_clear(unsigned index)
{
    p33_or_1byte(P3_WKUP_CPND, 1u << index);
}

void wake_enable_pin(unsigned index)
{
    p33_or_1byte(P3_WKUP_EN, 1u << index);
}

void power_wakeup_index_disable(uint8_t index)
{
    const uint8_t others = (uint8_t)~(1u << index);
    wake_clear(index);
    p33_and_1byte(P3_WKUP_EN, others);
    wake_mask &= others;
}

void power_wakeup_index_enable(uint8_t index)
{
    wake_clear(index);
    wake_enable_pin(index);
    wake_mask |= 1u << index;
}
