#include "driver/wakeup.h"
#include "driver/wake_source.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "reconstruction/literals.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include "driver/p33.h"

static uint8_t wake_mask = 0xff;

void wake_clear(unsigned index)
{
    p33_or(P3_WKUP_CPND, 1u << index);
}

static void enable_pin(unsigned index)
{
    p33_or(P3_WKUP_EN, 1u << index);
}

void wake_enable(unsigned index)
{
    wake_clear(index);
    enable_pin(index);
    wake_mask |= 1u << index;
}

void wake_disable_charger(void)
{
    wake_clear(7);
    p33_and(P3_WKUP_EN, 0x7f);
    wake_mask &= 0x7f;
}

enum { WAKE_BLUETOOTH = 2, AUX_PIN0 = 63, AUX_PIN1 = 64 };

static WakePin board_pins[] = {
    {0, 0, WAKE_BLUETOOTH, PA(15)},
    {1, 1, WAKE_BLUETOOTH, USB_DP},
};
static const uint8_t wake_policy[] = {WAKE_BLUETOOTH, WAKE_BLUETOOTH};

/* The two board variants point at the same PA15 and D+ configurations. */
const WakeConfig wake_profiles[2] = {
    {.ports = {[1] = &board_pins[0], [2] = &board_pins[1]},
     .charge = &wake_policy[0],
     .input = &wake_policy[1]},
    {.ports = {[1] = &board_pins[0], [2] = &board_pins[1]},
     .charge = &wake_policy[0],
     .input = &wake_policy[1]},
};

/* SI's RTC handler reads the selector at the first byte of internal RAM. */
uint8_t rtc_wake_pin;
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

static void route_wake(unsigned index, unsigned port, unsigned bit)
{
    if (port == USB_DP || port == AUX_PIN0)
        port = PD(0);
    p33_update(P3_WKUP_MAP + index, 0, 6, port | bit);
}

/* The BR23 port lists contain bit numbers local to each GPIO bank. */
static const uint8_t wake_pa[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
static const uint8_t wake_pb[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t wake_pc[] = {0, 1, 2, 3, 4, 5, 6, 7};

static void check_pin(const uint8_t *pins, unsigned count, unsigned bit)
{
    for (unsigned i = 0; i < count; ++i)
        if (pins[i] == bit)
            return;
    wake_pin_fault();
}

static Gpio *wake_port(unsigned group, unsigned bit)
{
    switch (group) {
        case 0:
            check_pin(wake_pa, sizeof wake_pa, bit);
            return GPIO_A;
        case 1:
            check_pin(wake_pb, sizeof wake_pb, bit);
            return GPIO_B;
        case 2:
            check_pin(wake_pc, sizeof wake_pc, bit);
            return GPIO_C;
        default:
            check_pin(shared_literals.wake_pd, sizeof shared_literals.wake_pd, bit);
            return GPIO_D;
    }
}

void wake_pin_configure(uint8_t index, const WakePin *pin)
{
    wake_pins[index] = *pin;
    unsigned number = pin->pin;
    if (number < FIRST_RTC_PIN) {
        unsigned bit = number & 15;
        Gpio *port = wake_port(number >> 4, bit);
        uint32_t mask = 1u << bit;
        port->direction |= mask;
        port->digital_high |= mask;
        if (pin->pull) {
            if (pin->falling) {
                port->pullup |= mask;
                port->pulldown &= ~mask;
            } else {
                port->pullup &= ~mask;
                port->pulldown |= mask;
            }
        }
        if (pin->falling)
            falling_edge(index);
        else
            rising_edge(index);
        wake_clear(index);
        enable_pin(index);
        p33_or(P3_WKUP_FLEN, 1u << index);
        route_wake(index, number & ~15u, bit);
        p33_update(P3_PORT_FLT, 0, 3, 0xff);
        return;
    }

    if (number == USB_DP || number == USB_DM) {
        unsigned line = number - USB_DP;
        USB_IO |= 1u << (13 + line);
        USB_IO |= 1u << (2 + line);
        if (pin->falling) {
            USB_IO |= 1u << (6 + line);
            USB_IO &= ~(1u << (4 + line));
        } else {
            USB_IO &= ~(1u << (6 + line));
            USB_IO |= 1u << (4 + line);
        }
    } else if (number != AUX_PIN0 && number != AUX_PIN1) {
        wake_pin_fault();
        return;
    }
    if (pin->falling)
        falling_edge(index);
    else
        rising_edge(index);
    wake_clear(index);
    enable_pin(index);
    route_wake(index, number < AUX_PIN0 ? USB_DP : AUX_PIN0, 8 + number - USB_DP);
}

void wake_pins_configure(const WakeConfig *config)
{
    for (unsigned i = 0; i < 8; i++)
        if (config->ports[i] && (wake_mask & (1u << i)))
            wake_pin_configure(i, config->ports[i]);
    RTC_CONTROL |= 1u << 4;
}

static INTERRUPT void wake_irq(void)
{
    if (RTC_CONTROL & 1) {
        collect_sources();
        uint8_t source = p33_read(R3_WKUP_SRC);
        if (source & 1)
            p33_write(R3_ALM_CON, p33_read(R3_ALM_CON) & 0xfe);
        if (source & 2)
            p33_update(R3_RST_CON, 6, 1, 1);
        if ((source & 8) && rtc_wake_pin < 2)
            p33_write(P3_WKUP_CPND, p33_read(P3_WKUP_PND) | (1u << rtc_wake_pin));
        for (unsigned i = 0; i < 4; i++)
            if (source & (16u << i))
                p33_update(R3_TIME_CPND, i, 1, 1);
    }
    for (unsigned bit = 5; bit <= 7; bit++)
        if (RTC_CONTROL & (1u << bit))
            RTC_CONTROL |= 1u << (bit + 8);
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
