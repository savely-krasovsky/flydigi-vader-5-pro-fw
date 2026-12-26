/* The primary handler uses short calls to the HID selectors. */
#pragma code_seg(".text.hid_descriptor_length")
#include "usb/hid_setup.h"

unsigned hid_setup(UsbDevice *device, UsbRequest *request)
{
    return dispatch_hid(device, request, true);
}

#pragma code_seg()
