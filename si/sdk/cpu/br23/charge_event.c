/* Only Soundbox charger events use this adapter. */
#include "include/jieli_types.h"
#include <asm/charge.h>
#include <asm/power_interface.h>
#include <device/device.h>
#include <system/event.h>

#include "driver/charger.h"
#include "driver/device.h"
#include "driver/wakeup.h"
#include "kernel/fault.h"

/* Soundbox calls the third comparator state a charge error. SI retains the supply. */
_Static_assert(CHARGE_EVENT_CHARGE_START == CHARGE_START &&
                   CHARGE_EVENT_CHARGE_CLOSE == CHARGE_CLOSE &&
                   CHARGE_EVENT_CHARGE_FULL == CHARGE_FULL &&
                   CHARGE_EVENT_CHARGE_ERR == CHARGE_KEEP &&
                   CHARGE_EVENT_LDO5V_IN == CHARGE_INPUT && CHARGE_EVENT_LDO5V_OFF == CHARGE_OFF,
               "Soundbox charger events");

extern int charge_init(const struct dev_node *node, void *arg);
const char log_tag_const_i_CHARGE = 0;

static int charger_start(const DeviceNode *node, const void *config)
{
    (void)node;
    return charge_init(NULL, (void *)config);
}

const DeviceOps charger_ops = {.init = charger_start};

void power_wakeup_set_wakeup_io(uint8_t index, struct port_wakeup *port)
{
    WakePin pin = {port->pullup_down_enable, port->edge, port->attribute, port->iomap};
    wake_pin_configure(index, &pin);
}

/* The Soundbox event type is 16 bits. SI uses the second byte for consumed. */
void sys_event_notify(struct sys_event *event)
{
    if (event->type != SYS_DEVICE_EVENT || event->arg != (void *)DEVICE_EVENT_FROM_CHARGE ||
        event->u.dev.value || event->u.dev.event > CHARGE_OFF)
        cpu_assert_debug();
    charger_notify(event->u.dev.event);
}
