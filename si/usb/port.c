#include "usb/bus.h"
#include "usb/interface.h"
#include "usb/usb_state.h"
#include <string.h>

static void bind_endpoints(uint8_t port, void *storage)
{
    usb_state.endpoints[port] = storage;
    if (storage)
        memset(storage, 0, sizeof(UsbEndpoints));
}

static void bind_setup(uint8_t port, UsbWorkspace *workspace)
{
    usb_state.workspace = workspace;
    if (!workspace)
        return;
    memset(workspace, 0, sizeof *workspace);
    usb_state.workspace->device.buffer = usb_state.workspace->data;
    usb_state.workspace->device.state = USB_DEFAULT;
    usb_configuration(port, usb_state.workspace->data);
}

void usb_prepare_port(UsbPort *ports, uint8_t port)
{
    unsigned first = port * (USB_ENDPOINTS + 1);
    memset(usb_state.rx + first, 0, sizeof usb_state.rx);
    memset(usb_state.tx_done + first, 0, sizeof usb_state.tx_done);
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
