#include "usb/config.h"
#include "base/state.h"
#include "kernel/heap.h"
#include "usb/device.h"
#include "usb/endpoint.h"
#include <stddef.h>

typedef struct {
    UsbEndpoints endpoints;
    UsbWorkspace workspace;
} UsbAllocation;

_Static_assert(sizeof(UsbAllocation) == 688 && offsetof(UsbAllocation, workspace) == 104,
               "USB port allocation");

MODULE_STATE UsbAllocation *usb_config_var[1];

unsigned usb_config(uint8_t port)
{
    usb_clear_handlers(port);
    if (!usb_config_var[port]) {
        usb_config_var[port] = heap_zero(sizeof(UsbAllocation));
        if (!usb_config_var[port])
            return UINT32_MAX;
    }

    /* Either owner may change while the ROM clears the first buffer. */
    usb_var_init(port, &usb_config_var[port]->endpoints);
    usb_setup_init(port, &usb_config_var[port]->workspace);
    return 0;
}

unsigned usb_release(uint8_t port)
{
    usb_var_init(port, NULL);
    usb_setup_init(port, NULL);
    if (usb_config_var[port]) {
        free(usb_config_var[port]);
        usb_config_var[port] = NULL;
    }
    return 0;
}
