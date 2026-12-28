#include "driver/br23.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/mass.h"
#include "usb/usb_state.h"

enum { GET_MAX_LUN = 0xfe, BULK_RESET = 0xff };

unsigned mass_setup(UsbDevice *device, UsbRequest *request)
{
    switch (request->type & USB_TYPE_MASK) {
        case USB_STANDARD:
            switch (request->request) {
                case USB_GET_STATUS:
                case USB_SET_INTERFACE:
                    device->phase = USB_IDLE;
                    break;
                case USB_GET_INTERFACE: {
                    uint8_t alternate = 0;
                    usb_stage(device, request->length, &alternate, 1);
                    break;
                }
            }
            break;
        case USB_CLASS:
            if (request->request == GET_MAX_LUN) {
                uint8_t *lun = device->buffer;
                usb_open_endpoint(USB_IN | 1, USB_BULK, false, usb_bulk.tx);
                usb_open_endpoint(1, USB_BULK, true, usb_bulk.rx);
                usb_state.rx[1] = mass_receive;
                USB_CONTROL &= ~USB_EP_DISABLE(1);
                *lun = 0;
                usb_stage(device, request->length, lun, 1);
            } else if (request->request == BULK_RESET)
                device->phase = USB_IDLE;
            break;
    }
    return 0;
}
