#include "usb/device.h"
#include "system/interrupt.h"
#include "usb/controller.h"

#pragma code_seg(".text.mass_start")
void usb_write_power(unsigned value)
{
    critical_enter();
    usb_write(USB_POWER, value);
    interrupt_unlock();
}

void usb_enable_events(unsigned mask)
{
    critical_enter();
    usb_write(USB_INTRUSBE, mask);
    interrupt_unlock();
}
#pragma code_seg()

unsigned usb_read_power(void)
{
    critical_enter();
    unsigned value = usb_read(USB_POWER);
    interrupt_unlock();
    return value;
}
