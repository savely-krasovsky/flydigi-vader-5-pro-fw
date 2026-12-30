#include "driver/cpu/br23/asm/power_interface.h"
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
        case USB_ADDRESS_PENDING:
            usb_ep0_Set_ignore(0, device->address);
            device->address = 0;
            break;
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
    if (status & CSR0P_SentStall) {
        usb_write_csr0(0, 0);
        if (device->phase != USB_ADDRESS_PENDING)
            device->phase = USB_IDLE;
        return;
    }
    if (status & CSR0P_SetupEnd) {
        usb_write_csr0(0, CSR0P_ClrSetupEnd);
        if (device->phase != USB_ADDRESS_PENDING)
            device->phase = USB_IDLE;
    }
    switch (device->phase) {
        case USB_IDLE:
            if (status & CSR0P_RxPktRdy) {
                usb_dispatch_setup(device, &device->phase);
                finish_setup(device);
            }
            break;
        case USB_DATA_IN:
            usb_control_tx(device);
            break;
        case USB_DATA_OUT:
            if (status & CSR0P_RxPktRdy)
                receive_data(device);
            break;
        case USB_ADDRESS_PENDING:
            if (status & CSR0P_RxPktRdy) {
                device->phase = USB_IDLE;
                usb_recover_io_status(0);
            }
            break;
        default:
            break;
    }
}

static void bus_events(UsbDevice *device, unsigned events)
{
    if (events & INTRUSB_RESET_BABBLE) {
        usb_bus_reset(device);
        usb_read_power(0);
        if (usb_bus_event(INTRUSB_RESET_BABBLE)) {
            usb_state.idle = 0;
            p33_soft_reset();
        }
        usb_state.idle = 0;
    }
    if (events & INTRUSB_RESUME) {
        usb_resume();
        usb_state.idle = 0;
        if (usb_bus_event(INTRUSB_RESUME))
            p33_soft_reset();
    }
    if (events & INTRUSB_SUSPEND) {
        usb_bus_event(INTRUSB_SUSPEND);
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
