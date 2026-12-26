#include "driver/wakeup.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "reconstruction/ram.h"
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

static void wake_pin_configure(unsigned index, const WakePin *pin)
{
    wake_pins[index] = *pin;
    unsigned number = pin->pin;
    if (number < FIRST_RTC_PIN) {
        static Gpio *const ports[] = {GPIO_A, GPIO_B, GPIO_C, GPIO_D};
        static const uint8_t widths[] = {16, 12, 8, 5};
        unsigned group = number >> 4;
        unsigned bit = number & 15;
        if (bit >= widths[group])
            p33_reset();
        Gpio *port = ports[group];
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
        p33_reset();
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

static uint8_t collect_sources(void)
{
    uint8_t source = p33_read(P3_WKUP_SRC);
    uint8_t attributes = 0;
    if (source & 2) {
        uint8_t pending = p33_read(P3_WKUP_PND);
        for (unsigned i = 0; i < 8; i++) {
            if (pending & (1u << i)) {
                p33_write(P3_WKUP_CPND, 1u << i);
                attributes |= wake_pins[i].attributes;
            }
        }
    }
    if (source & 8) {
        if (p33_read(P3_WKUP_SUB) & 1)
            p33_update(P3_LVCMP_CON, 6, 1, 1);
        if (p33_read(P3_WKUP_SUB) & 2)
            p33_update(P3_LDO5V_CON, 6, 1, 1);
        if (p33_read(P3_WKUP_SUB) & 4)
            p33_update(P3_L5DEM_CON, 6, 1, 1);
        if (controller.on_input_wake)
            controller.on_input_wake();
        attributes |= input_attributes;
    }
    if (source & 64) {
        charger_update(P3_CHG_WKUP, 6, 1, 1);
        charger_update(P3_CHG_WKUP, 1, 1, 0);
        charger_update(P3_CHG_WKUP, 0, 1, 0);
        if (controller.on_full_wake)
            controller.on_full_wake();
        attributes |= charge_attributes;
    }
    if (source & 128)
        for (;;) {
        }
    return attributes;
}

uint8_t wake_sources(void)
{
    return collect_sources();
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
