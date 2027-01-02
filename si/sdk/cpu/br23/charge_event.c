#include "base/jieli.h"
#include <asm/charge.h>
#include <asm/power_interface.h>

#include "driver/charger.h"
#include "driver/wakeup.h"

/* Soundbox calls the third comparator state a charge error. SI retains the supply. */
_Static_assert(CHARGE_EVENT_CHARGE_START == CHARGE_START &&
                   CHARGE_EVENT_CHARGE_CLOSE == CHARGE_CLOSE &&
                   CHARGE_EVENT_CHARGE_FULL == CHARGE_FULL &&
                   CHARGE_EVENT_CHARGE_ERR == CHARGE_KEEP &&
                   CHARGE_EVENT_LDO5V_IN == CHARGE_INPUT && CHARGE_EVENT_LDO5V_OFF == CHARGE_OFF,
               "Soundbox charger events");

void power_wakeup_set_wakeup_io(uint8_t index, struct port_wakeup *port)
{
    WakePin pin = {port->pullup_down_enable, port->edge, port->attribute, port->iomap};
    wake_pin_configure(index, &pin);
}
