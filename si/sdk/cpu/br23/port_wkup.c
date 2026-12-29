#include "driver/port_wkup.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "kernel/interrupt.h"

enum { PORT_CHANNEL = 1u, PORT_PIN_MASK = 63, PORT_PRIORITY = 3 };

typedef struct {
    void (*callback)(void);
    unsigned pin;
    volatile uint8_t armed;
    uint8_t both_edges;
} PortWake;

MODULE_STATE PortWake port_wkup;

static void arm_edge(unsigned pin, bool falling)
{
    if (falling)
        WAKEUP->edge |= PORT_CHANNEL;
    else
        WAKEUP->edge &= ~PORT_CHANNEL;
    gpio_pullup(pin, falling);
    gpio_pulldown(pin, !falling);
}

static INTERRUPT void port_wkup_irq_fun(void)
{
    if (!(WAKEUP->pending & PORT_CHANNEL))
        return;
    WAKEUP->clear |= PORT_CHANNEL;
    if (port_wkup.callback)
        port_wkup.callback();

    /* The callback can disarm the channel. Only a dual-edge input
     * needs a second acknowledgement and the opposite pull bias. */
    if (!port_wkup.armed || !port_wkup.both_edges)
        return;
    WAKEUP->clear |= PORT_CHANNEL;
    arm_edge(port_wkup.pin, !(WAKEUP->edge & PORT_CHANNEL));
}

void port_wkup_interrupt_init(unsigned pin, uint8_t trigger_edge, void (*callback)(void))
{
    port_wkup.armed = 0;
    WAKEUP->enable &= ~PORT_CHANNEL;
    gpio_digital(pin, true);
    gpio_direction(pin, true);
    arm_edge(pin, trigger_edge != PORT_WKUP_RISING);
    port_wkup.pin = pin;
    port_wkup.both_edges = trigger_edge == PORT_WKUP_BOTH;
    if (callback)
        port_wkup.callback = callback;
    interrupt_register(IRQ_PORT, PORT_PRIORITY, port_wkup_irq_fun);
    INPUT_MAP &= ~PORT_PIN_MASK;
    INPUT_MAP |= pin;
    WAKEUP->clear |= PORT_CHANNEL;
    WAKEUP->enable |= PORT_CHANNEL;
    port_wkup.armed = 1;
}
