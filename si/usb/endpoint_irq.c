#include "usb/endpoint.h"
#include "system/interrupt.h"
#include "usb/controller.h"

/* Endpoint masks occupy two neighbouring indirect registers. A disable
 * request for -1 clears both bytes, but still reads the previous mask. */
static inline void update_interrupt(unsigned reg, int endpoint, bool enable)
{
    critical_enter();
    unsigned mask = usb_read(reg);
    mask |= usb_read(reg + 1) << 8;
    if (enable)
        mask |= 1u << endpoint;
    else if (endpoint == -1)
        mask = 0;
    else
        mask &= (uint16_t)~(1u << endpoint);
    usb_write(reg, (uint8_t)mask);
    usb_write(reg + 1, (uint8_t)(mask >> 8));
    interrupt_unlock();
}

void usb_enable_tx(unsigned endpoint)
{
    update_interrupt(USB_INTRTXE, endpoint, true);
}

void usb_disable_tx(int endpoint)
{
    update_interrupt(USB_INTRTXE, endpoint, false);
}

void usb_enable_rx(unsigned endpoint)
{
    update_interrupt(USB_INTRRXE, endpoint, true);
}

void usb_disable_rx(int endpoint)
{
    update_interrupt(USB_INTRRXE, endpoint, false);
}
