#include "driver/p33.h"
#include "driver/usb.h"
#include "usb/bus.h"
#include "usb/config.h"
#include "usb/control.h"
#include "usb/request.h"
#include "usb/usb_state.h"

static void finish_setup(UsbDevice *device)
{
    switch (device->phase) {
        case USB_IDLE:
            usb_ep0_RxPktEnd(0);
            break;
        case USB_DATA_IN:
        case USB_DATA_OUT:
            usb_ep0_ClrRxPktRdy(0);
            break;
        case USB_STALL:
            device->phase = USB_IDLE;
            usb_ep0_Set_Stall(0);
            break;
        case USB_ADDRESS_PENDING: {
            /* Save the address before waiting for stall completion. */
            uint8_t address = device->address;
            usb_ep0_Set_Stall(0);
            while (!(usb_read_csr0(0) & USB_SENT_STALL)) {
            }
            usb_phy_input(true);
            usb_write_faddr(0, address);
            device->address = 0;
            break;
        }
        default:
            break;
    }
    if (device->phase == USB_DATA_IN)
        usb_control_tx(device);
}

static void receive_data(UsbDevice *device)
{
    if (device->receive) {
        unsigned phase = device->receive(device, &usb_state.workspace->request);
        device->phase = phase;
        if (phase != USB_DATA_OUT)
            device->receive = NULL;
    } else
        device->phase = USB_IDLE;
    if (device->phase)
        usb_ep0_ClrRxPktRdy(0);
    else
        usb_ep0_RxPktEnd(0);
}

static void control_irq(UsbDevice *device)
{
    if (device->flags & USB_APPLY_ADDRESS) {
        usb_state.workspace->device.state = USB_ADDRESSED;
        usb_write_faddr(0, device->address);
        device->flags &= ~USB_APPLY_ADDRESS;
    }
    unsigned status = usb_read_csr0(0);
    if (status & USB_SENT_STALL) {
        usb_write_csr0(0, 0);
        if (device->phase != USB_ADDRESS_PENDING)
            device->phase = USB_IDLE;
        return;
    }
    if (status & USB_SETUP_END) {
        usb_write_csr0(0, USB_CLEAR_SETUP);
        if (device->phase != USB_ADDRESS_PENDING)
            device->phase = USB_IDLE;
    }
    switch (device->phase) {
        case USB_IDLE:
            if (status & USB_RX_READY) {
                usb_dispatch_setup(device, &device->phase);
                finish_setup(device);
            }
            break;
        case USB_DATA_IN:
            usb_control_tx(device);
            break;
        case USB_DATA_OUT:
            if (status & USB_RX_READY)
                receive_data(device);
            break;
        case USB_ADDRESS_PENDING:
            if (status & USB_RX_READY) {
                device->phase = USB_IDLE;
                usb_write_faddr(0, 0);
                usb_phy_input(false);
            }
            break;
        default:
            break;
    }
}

static void bus_events(UsbDevice *device, unsigned events)
{
    if (events & USB_EVENT_RESET) {
        usb_bus_reset(device);
        usb_read_power(0);
        if (usb_bus_event(USB_EVENT_RESET)) {
            usb_state.idle = 0;
            p33_reset();
        }
        usb_state.idle = 0;
    }
    if (events & USB_EVENT_RESUME) {
        usb_resume();
        usb_state.idle = 0;
        if (usb_bus_event(USB_EVENT_RESUME))
            p33_reset();
    }
    if (events & USB_EVENT_SUSPEND) {
        usb_bus_event(USB_EVENT_SUSPEND);
        usb_bus_reset(device);
        usb_suspend();
        usb_state.idle = 1;
    }
}

UsbDevice *usb_control_irq(unsigned events, unsigned tx)
{
    /* Latched completions retain the device offset even when shutdown
     * has cleared the workspace. EP0 checks the active port separately. */
    UsbWorkspace *workspace = usb_state.workspace;
    UsbDevice *device =
        workspace ? &workspace->device : (UsbDevice *)offsetof(UsbWorkspace, device);
    usb_phy_enable_io();
    bus_events(device, events);
    if ((tx & 1) && usb_state.workspace)
        control_irq(device);
    return device;
}
