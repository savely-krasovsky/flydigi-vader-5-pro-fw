#include "usb/mass.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/mailbox.h"
#include "usb/control.h"
#include "usb/controller.h"
#include <string.h>

enum { GET_MAX_LUN = 0xfe, BULK_RESET = 0xff, SECTOR_BUFFER = 2 * BANK_SIZE };

static const uint8_t mass_interface[] = {USB_INTERFACE(0, 2, 8, 6, 0x50, 0),
                                         USB_ENDPOINT(USB_IN | 1, USB_BULK, USB_PACKET_SIZE, 1),
                                         USB_ENDPOINT(1, USB_BULK, USB_PACKET_SIZE, 1)};

uint8_t mass_rx[2 * USB_DMA_STRIDE];

int mass_start(void)
{
    if (controller.mass)
        return 0;

    controller.mass = heap_zero(sizeof(MassStorage));
    if (!controller.mass)
        return -1;
    controller.mass->buffer = malloc(SECTOR_BUFFER);
    if (!controller.mass->buffer)
        return -1;
    controller.mass->media = NULL;
    return 0;
}

int mass_stop(void)
{
    if (controller.mass) {
        if (controller.mass->buffer) {
            free(controller.mass->buffer);
            controller.mass->buffer = NULL;
        }
        free(controller.mass);
        controller.mass = NULL;
    }
    return 0;
}

unsigned mass_notify(MassNotify notify)
{
    if (!controller.mass)
        return 0;
    controller.mass->notify = notify;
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

unsigned mass_setup(UsbDevice *device, UsbRequest *request)
{
    uint8_t alternate = 0;
    switch (request->type & USB_TYPE_MASK) {
        case USB_STANDARD:
            if (request->request == USB_GET_INTERFACE)
                usb_stage(device, request->length, &alternate, 1);
            else if (request->request == USB_SET_INTERFACE || request->request == USB_GET_STATUS)
                device->phase = USB_IDLE;
            break;
        case USB_CLASS:
            if (request->request == GET_MAX_LUN) {
                uint8_t *lun = device->buffer;
                usb_open_endpoint(USB_IN | 1, USB_BULK, false, usb_tx);
                usb_open_endpoint(1, USB_BULK, true, mass_rx);
                controller.usb_rx[1] = mass_receive;
                USB_CONTROL &= ~USB_EP_DISABLE(1);
                *lun = 0;
                usb_stage(device, request->length, lun, 1);
            } else if (request->request == BULK_RESET)
                device->phase = USB_IDLE;
            break;
    }
    return 0;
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
    if (controller.mass && controller.mass->notify)
        controller.mass->notify(device);
}

MessageResult mass_wait(Message *message)
{
    return mailbox_receive(message);
}
