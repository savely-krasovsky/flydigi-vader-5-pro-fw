#include "usb/bus.h"
#include "driver/usb.h"
#include "usb/config.h"
#include "usb/interface.h"
#include "usb/usb_state.h"
#include <string.h>

void usb_bus_reset(UsbDevice *device)
{
    usb_state.workspace->device.state = USB_DEFAULT;
    usb_set_address(0);
    usb_disable_data_endpoints(USB_ENDPOINTS);

    if (usb_state.workspace)
        for (unsigned i = 0; i < USB_INTERFACES; i++)
            if (usb_state.workspace->reset[i])
                usb_state.workspace->reset[i](device, UINT32_MAX);
}

void usb_resume(void)
{
    usb_phy_resume();
    usb_set_address(usb_state.workspace->device.address);
    usb_state.workspace->device.state = USB_ADDRESSED;
}

void usb_var_init(uint8_t port, void *storage)
{
    usb_state.endpoints[port] = storage;
    if (storage)
        memset(storage, 0, sizeof(UsbEndpoints));
}

void usb_setup_init(uint8_t port, void *storage)
{
    UsbWorkspace *workspace = storage;
    usb_state.workspace = workspace;
    if (!workspace)
        return;
    memset(workspace, 0, sizeof *workspace);
    usb_state.workspace->device.buffer = usb_state.workspace->data;
    usb_state.workspace->device.state = USB_DEFAULT;
    usb_configuration(port, usb_state.workspace->data);
}

void usb_clear_handlers(uint8_t port)
{
    unsigned first = port * (USB_ENDPOINTS + 1);
    memset((void *)(usb_state.rx + first), 0, sizeof usb_state.rx);
    memset((void *)(usb_state.tx_done + first), 0, sizeof usb_state.tx_done);
}
