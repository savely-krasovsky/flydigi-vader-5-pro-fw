#include "usb/mass.h"
#include "driver/br23.h"
#include "usb/controller.h"
#include "usb/mass_state.h"
#include <string.h>

MassState mass_state;
static const uint8_t mass_interface[] = {USB_INTERFACE(0, 2, 8, 6, 0x50, 0),
                                         USB_ENDPOINT(USB_IN | 1, USB_BULK, USB_PACKET_SIZE, 1),
                                         USB_ENDPOINT(1, USB_BULK, USB_PACKET_SIZE, 1)};

unsigned mass_notify(MassNotify notify)
{
    if (!mass_state.storage)
        return 0;
    mass_state.storage->notify = notify;
    return 1;
}

unsigned mass_configure(unsigned port, uint8_t *output, unsigned *interface)
{
    (void)port;
    memcpy(output, mass_interface, sizeof mass_interface);
    output[2] = *interface;
    usb_register_setup(*interface, mass_setup);
    usb_register_reset(*interface, mass_reset);
    ++*interface;
    return sizeof mass_interface;
}

void mass_reset(UsbDevice *device, unsigned interface)
{
    (void)device;
    (void)interface;
    USB_CONTROL |= USB_EP_DISABLE(1);
}

void mass_receive(UsbDevice *device, unsigned endpoint)
{
    (void)endpoint;
    if (mass_state.storage && mass_state.storage->notify)
        mass_state.storage->notify(device);
}
