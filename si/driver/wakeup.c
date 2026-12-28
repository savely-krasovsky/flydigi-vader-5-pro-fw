#include "driver/wakeup.h"
#include "driver/wake_source.h"
#include "driver/br23.h"
#include "driver/usb_pad.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include "driver/p33.h"

uint8_t wake_mask = 0xff;

enum { WAKE_BLUETOOTH = 2, AUX_PIN0 = 63, AUX_PIN1 = 64 };

static WakePin board_pins[] = {
    {0, 0, WAKE_BLUETOOTH, PA(15)},
    {1, 1, WAKE_BLUETOOTH, USB_DP},
};
const uint8_t wake_policy[] = {WAKE_BLUETOOTH, WAKE_BLUETOOTH};

/* The two board variants point at the same PA15 and D+ configurations. */
const WakeConfig wake_profiles[2] = {
    {.ports = {[1] = &board_pins[0], [2] = &board_pins[1]},
     .charge = &wake_policy[0],
     .input = &wake_policy[1]},
    {.ports = {[1] = &board_pins[0], [2] = &board_pins[1]},
     .charge = &wake_policy[0],
     .input = &wake_policy[1]},
};

const WakeConfig *active_wake;
WakePin wake_pins[8];
uint8_t charge_attributes, input_attributes;

static void falling_edge(unsigned index)
{
    p33_or(P3_WKUP_EDGE, 1u << index);
}

static void rising_edge(unsigned index)
{
    p33_and(P3_WKUP_EDGE, ~(1u << index));
}

/* The final pad path branches back to route_wake with a short jump. */
#pragma code_seg(".text")

/* Unassigned channels leave the register selector at zero. The USB
 * and auxiliary pads share the upper positions in bank D. */
static void route_wake(uint8_t index, uint8_t port, uint8_t bit)
{
    unsigned reg = 0;
    switch (index) {
        case 0:
            reg = P3_PORT_SEL10;
            break;
        case 1:
            reg = P3_PORT_SEL11;
            break;
        case 2:
            reg = P3_PORT_SEL12;
            break;
        case 3:
            reg = P3_PORT_SEL13;
            break;
        case 4:
            reg = P3_PORT_SEL14;
            break;
        case 5:
            reg = P3_PORT_SEL15;
            break;
        case 6:
            reg = P3_PORT_SEL16;
            break;
        case 7:
            reg = P3_PORT_SEL17;
            break;
    }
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
        case AUX_PIN0:
            bank = PD(0);
            break;
    }
    p33_update(reg, 0, 6, bank | bit);
}

/* The BR23 port lists contain bit numbers local to each GPIO bank. */
const uint8_t wake_pa[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
const uint8_t wake_pb[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
const uint8_t wake_pc[] = {0, 1, 2, 3, 4, 5, 6, 7};

static Gpio *wake_port(uint8_t number)
{
#define GPIO_BANK(group, pins, port)                                                               \
    case group:                                                                                    \
        for (unsigned i = 0; i < sizeof(pins); ++i)                                                \
            if ((number & 15) == (pins)[i])                                                        \
                return port;                                                                       \
        wake_pin_fault();                                                                          \
        return port

    switch (number >> 4) {
        GPIO_BANK(0, catalog.wake_pa, GPIO_A);
        GPIO_BANK(1, catalog.wake_pb, GPIO_B);
        GPIO_BANK(2, catalog.wake_pc, GPIO_C);
        GPIO_BANK(3, catalog.literals.pin_reply.wake_pd, GPIO_D);
        default:
            return NULL;
    }
#undef GPIO_BANK
}

/* The USB pair uses the high-threshold inputs for wake, as do the GPIO banks. */
static unsigned configure_usb_wake(uint8_t index, uint8_t number, bool falling,
                                   unsigned initial_line)
{
#define USB_WAKE_INPUT(pin)                                                                        \
    do {                                                                                           \
        USB_PAD_SET(pin, USB_PAD_DIGITAL_HIGH, true);                                              \
        USB_PAD_SET(pin, USB_PAD_INPUT, true);                                                     \
        if (falling) {                                                                             \
            USB_PAD_SET(pin, USB_PAD_PULLUP, true);                                                \
            USB_PAD_SET(pin, USB_PAD_PULLDOWN, false);                                             \
            falling_edge(index);                                                                   \
        } else {                                                                                   \
            USB_PAD_SET(pin, USB_PAD_PULLUP, false);                                               \
            USB_PAD_SET(pin, USB_PAD_PULLDOWN, true);                                              \
            rising_edge(index);                                                                    \
        }                                                                                          \
    } while (0)

    switch (number) {
        case USB_DP:
            USB_WAKE_INPUT(USB_DP);
            return 8;
        case USB_DM:
            USB_WAKE_INPUT(USB_DM);
            return 9;
        default:
            wake_pin_fault();
            return initial_line;
    }
#undef USB_WAKE_INPUT
}

static unsigned configure_aux_wake(uint8_t index, uint8_t number, bool falling,
                                   unsigned initial_line)
{
    switch (number) {
        case AUX_PIN0:
            if (falling)
                falling_edge(index);
            else
                rising_edge(index);
            return 10;
        case AUX_PIN1:
            if (falling)
                falling_edge(index);
            else
                rising_edge(index);
            return 11;
        default:
            wake_pin_fault();
            return initial_line;
    }
}

void wake_pin_configure(uint8_t index, const WakePin *pin)
{
    /* A P33 reset normally ends execution. If the pad fault handler
     * returns, the original code routes the low byte of the caller's
     * R4. Capture it before any register reuse, including in GPIO. */
    register unsigned initial_line __asm__("r4");
    __asm__ volatile("" : "=r"(initial_line));
    /* GPIO rechecks the caller's pull and edge after enabling input.
     * USB and auxiliary pads use the saved edge. */
    WakePin *saved = &wake_pins[index];
    saved->pull = pin->pull;
    uint8_t falling = pin->falling;
    saved->falling = falling;
    saved->attributes = pin->attributes;
    uint8_t number = pin->pin;
    saved->pin = number;

    unsigned group = number < FIRST_RTC_PIN
                         ? number & ~15u
                         : (number == AUX_PIN0 || number == AUX_PIN1 ? AUX_PIN0 : USB_DP);
    switch (group) {
        case PA(0):
        case PB(0):
        case PC(0):
        case PD(0): {
            unsigned bank = number & ~15u;
            unsigned bit = number & 15;
            Gpio *port = wake_port(number);
            if (!port)
                return;
            uint32_t mask = 1u << bit;
            port->direction |= mask;
            port->digital_high |= mask;
            uint8_t pull = pin->pull;
            if (pin->falling) {
                if (pull) {
                    port->pullup |= mask;
                    port->pulldown &= ~mask;
                }
                falling_edge(index);
            } else {
                if (pull) {
                    port->pullup &= ~mask;
                    port->pulldown |= mask;
                }
                rising_edge(index);
            }
            wake_clear(index);
            wake_enable_pin(index);
            p33_or(P3_WKUP_FLEN, 1u << index);
            route_wake(index, bank, bit);
            p33_update(P3_PORT_FLT, 0, 3, 0xff);
            break;
        }
        case USB_DP: {
            unsigned line = configure_usb_wake(index, number, falling, initial_line);
            wake_clear(index);
            wake_enable_pin(index);
            route_wake(index, USB_DP, line);
            break;
        }
        case AUX_PIN0: {
            unsigned line = configure_aux_wake(index, number, falling, initial_line);
            wake_clear(index);
            wake_enable_pin(index);
            route_wake(index, AUX_PIN0, line);
            break;
        }
        default:
            wake_pin_fault();
            break;
    }
}

#pragma code_seg()

void wake_pins_configure(const WakeConfig *config)
{
    for (unsigned i = 0; i < 8; i++)
        if (config->ports[i] && (wake_mask & (1u << i)))
            wake_pin_configure(i, config->ports[i]);
    RTC_CONTROL |= 1u << 4;
}

enum {
    RTC_ALARM = 1u << 0,
    RTC_RESET = 1u << 1,
    RTC_PAD = 1u << 3,
    RTC_256HZ = 1u << 4,
    RTC_64HZ = 1u << 5,
    RTC_2HZ = 1u << 6,
    RTC_1HZ = 1u << 7
};

static INTERRUPT void wake_irq(void)
{
    if (RTC_CONTROL & 1) {
        collect_sources();
        uint8_t source = p33_read(R3_WKUP_SRC);
        if (source & RTC_ALARM)
            p33_write(R3_ALM_CON, p33_read(R3_ALM_CON) & 0xfe);
        if (source & RTC_RESET)
            p33_update(R3_RST_CON, 6, 1, 1);
        if (source & RTC_PAD) {
            uint8_t pin = RTC_WAKE_SELECTOR;
            if (pin < 2)
                p33_write(P3_WKUP_CPND, p33_read(P3_WKUP_PND) | (1u << pin));
        }
        if (source & RTC_256HZ)
            p33_update(R3_TIME_CPND, 0, 1, 1);
        if (source & RTC_64HZ)
            p33_update(R3_TIME_CPND, 1, 1, 1);
        if (source & RTC_2HZ)
            p33_update(R3_TIME_CPND, 2, 1, 1);
        if (source & RTC_1HZ)
            p33_update(R3_TIME_CPND, 3, 1, 1);
    }
    if (RTC_CONTROL & (1u << 5))
        RTC_CONTROL |= 1u << 13;
    if (RTC_CONTROL & (1u << 6))
        RTC_CONTROL |= 1u << 14;
    if (RTC_CONTROL & (1u << 7))
        RTC_CONTROL |= 1u << 15;
}

void wake_configure(const WakeConfig *config)
{
    active_wake = config;
    p33_read(P3_WKUP_SRC);
    p33_read(P3_WKUP_PND);
    p33_write(P3_ANA_LAT, 0);
    wake_pins_configure(config);
    input_attributes = *config->input;
    charge_attributes = *config->charge;
    RTC_CONTROL |= 1u << 4;
    interrupt_register(IRQ_RTC, 1, wake_irq);
}
