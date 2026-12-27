#include "usb/bus.h"
#include "reconstruction/ram.h"
#include "usb/interface.h"
#include <string.h>

#pragma code_seg(".text.mass_start")
static void bind_endpoints(uint8_t port, void *storage)
{
    controller.endpoints[port] = storage;
    if (storage)
        memset(storage, 0, sizeof(UsbEndpoints));
}

static void bind_setup(uint8_t port, UsbWorkspace *workspace)
{
    controller.usb = workspace;
    if (!workspace)
        return;
    memset(workspace, 0, sizeof *workspace);
    controller.usb->device.buffer = controller.usb->data;
    controller.usb->device.state = USB_DEFAULT;
    usb_configuration(port, controller.usb->data);
}

void usb_prepare_port(UsbPort *ports, uint8_t port)
{
    unsigned first = port * (USB_ENDPOINTS + 1);
    memset(controller.usb_rx + first, 0, sizeof controller.usb_rx);
    memset(controller.usb_tx_done + first, 0, sizeof controller.usb_tx_done);
    if (!usb_reserve_memory(&ports[port]))
        return;

    /* Publish each buffer before clearing it. Both owners can change
     * during a ROM fill, so resume with the current live pointer. */
    bind_endpoints(port, &ports[port].memory->endpoints);
    bind_setup(port, &ports[port].memory->workspace);
}

void usb_release_port(UsbPort *ports, uint8_t port)
{
    bind_endpoints(port, NULL);
    bind_setup(port, NULL);
    usb_free_memory(&ports[port]);
}
#pragma code_seg()
