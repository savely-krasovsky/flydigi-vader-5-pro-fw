#include "usb/hid_setup.h"

unsigned hid_setup(UsbDevice *device, UsbRequest *request)
{
    return dispatch_hid(device, request, true);
}
