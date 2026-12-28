#include "usb/bus.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "kernel/heap.h"
#include "usb/controller.h"
#include "usb/interface.h"
#include "usb/mass.h"
#include "usb/mass_state.h"
#include "usb/media.h"
#include "usb/usb_state.h"
#include <string.h>

void usb_set_address(unsigned address)
{
    critical_enter();
    usb_select(0);
    usb_write(USB_FADDR, address);
    interrupt_unlock();
}

void usb_bus_reset(UsbDevice *device)
{
    usb_state.workspace->device.state = USB_DEFAULT;
    usb_set_address(0);
    /* The controller gates each data endpoint separately. EP0 remains
     * available for setup packets while the interfaces reset. */
    USB_CONTROL |= USB_EP_DISABLE(1);
    USB_CONTROL |= USB_EP_DISABLE(2);
    USB_CONTROL |= USB_EP_DISABLE(3);
    USB_CONTROL |= USB_EP_DISABLE(4);

    if (usb_state.workspace)
        for (unsigned i = 0; i < USB_INTERFACES; i++)
            if (usb_state.workspace->reset[i])
                usb_state.workspace->reset[i](device, UINT32_MAX);
}

void usb_resume_reset(void)
{
    p33_reset();
}

void usb_resume(void)
{
    USB_CONTROL |= USB_PHY_ON;
    USB_IO &= ~USB_PIN_MODE;
    usb_set_address(usb_state.workspace->device.address);
    usb_state.workspace->device.state = USB_ADDRESSED;
}

void usb_suspend(void)
{
    enum { DP_PULLUP = 1u << 6, DP_PULLDOWN = 1u << 4, DP_INPUT = 1u << 2 };
    USB_IO |= DP_PULLUP;
    USB_IO &= ~DP_PULLDOWN;
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    USB_IO |= DP_INPUT;
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    usb_read(USB_INTRUSB);
}

enum { SECTOR_BUFFER = 2 * BANK_SIZE };

bool usb_reserve_memory(UsbPort *port)
{
    if (!port->memory)
        port->memory = heap_zero(sizeof(UsbAllocation));
    return port->memory != NULL;
}

void usb_free_memory(UsbPort *port)
{
    if (port->memory) {
        free(port->memory);
        port->memory = NULL;
    }
}

int mass_start(void)
{
    if (mass_state.storage)
        return 0;

    mass_state.storage = heap_zero(sizeof(MassStorage));
    if (!mass_state.storage)
        return -1;
    mass_state.storage->buffer = malloc(SECTOR_BUFFER);
    if (!mass_state.storage->buffer)
        return -1;
    mass_state.storage->media = NULL;
    return 0;
}

int mass_stop(void)
{
    if (mass_state.storage) {
        if (mass_state.storage->buffer) {
            free(mass_state.storage->buffer);
            mass_state.storage->buffer = NULL;
        }
        free(mass_state.storage);
        mass_state.storage = NULL;
    }
    return 0;
}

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
