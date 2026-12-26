#include "usb/controller.h"
#include "driver/br23.h"
#include "system/interrupt.h"

enum { READ = 1u << 14, ACK = 1u << 15, RETRIES = 20000 };

void usb_write(unsigned reg, unsigned value)
{
    if (!(USB_CONTROL & USB_RELEASE_RESET))
        return;
    USB_CONTROL1 = (uint16_t)(reg << 8) | (uint8_t)value;
    __builtin_pi32v2_csync();
    unsigned retries = RETRIES;
    while (!(USB_CONTROL1 & ACK))
        if (!retries--)
            return;
}

void usb_select(unsigned endpoint)
{
    usb_write(USB_INDEX, endpoint);
}

unsigned usb_read(unsigned reg)
{
    if (!(USB_CONTROL & USB_RELEASE_RESET))
        return 0;
    USB_CONTROL1 = READ | (uint16_t)(reg << 8);
    __builtin_pi32v2_csync();
    unsigned retries = RETRIES;
    while (!(USB_CONTROL1 & ACK))
        if (!retries--)
            return 0;
    return (uint8_t)USB_CONTROL1;
}

uint16_t usb_rx_count(unsigned endpoint)
{
    critical_enter();
    usb_select(endpoint);
    unsigned low = usb_read(USB_RXCOUNT_L);
    unsigned high = usb_read(USB_RXCOUNT_H);
    interrupt_unlock();
    return low | (high << 8);
}
