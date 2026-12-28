#include "usb/irq.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "system/connection.h"
#include "system/flags.h"
#include "usb/bus.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/request.h"
#include "usb/usb_state.h"

enum { ENABLE_IO = 1u << 12, INPUT_PINS = 3u << 2 };

static UsbInterrupts enabled_events(void)
{
    UsbInterrupts flags;
    critical_enter();
    flags.bus = usb_read(USB_INTRUSBE);
    flags.tx = usb_read(USB_INTRTXE);
    flags.tx |= usb_read(USB_INTRTXE + 1) << 8;
    flags.rx = usb_read(USB_INTRRXE);
    flags.rx |= usb_read(USB_INTRRXE + 1) << 8;
    interrupt_unlock();
    return flags;
}

static void finish_setup(UsbDevice *device)
{
    switch (device->phase) {
        case USB_IDLE:
            usb_ack_status();
            break;
        case USB_DATA_IN:
        case USB_DATA_OUT:
            usb_ack_data();
            break;
        case USB_STALL:
            device->phase = USB_IDLE;
            usb_stall();
            break;
        case USB_ADDRESS_PENDING: {
            /* Save the address before waiting for stall completion. */
            uint8_t address = device->address;
            usb_stall();
            while (!(usb_control_status() & USB_SENT_STALL)) {
            }
            /* The meaning of these bits is unknown. */
            while (USB_CONTROL & 0x30000) {
            }
            USB_IO |= USB_PIN_MODE | INPUT_PINS;
            usb_set_address(address);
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
        usb_ack_data();
    else
        usb_ack_status();
}

static void control_irq(UsbDevice *device)
{
    if (device->flags & USB_APPLY_ADDRESS) {
        usb_state.workspace->device.state = USB_ADDRESSED;
        usb_set_address(device->address);
        device->flags &= ~USB_APPLY_ADDRESS;
    }
    unsigned status = usb_control_status();
    if (status & USB_SENT_STALL) {
        usb_control_write(0);
        if (device->phase != USB_ADDRESS_PENDING)
            device->phase = USB_IDLE;
        return;
    }
    if (status & USB_SETUP_END) {
        usb_control_write(USB_CLEAR_SETUP);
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
                usb_set_address(0);
                USB_IO &= ~USB_PIN_MODE;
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
        usb_read_power();
        if (link_flags_test(USB_HOST)) {
            usb_state.idle = 0;
            usb_resume_reset();
        }
        usb_state.idle = 0;
    }
    if (events & USB_EVENT_RESUME) {
        usb_resume();
        usb_state.idle = 0;
        usb_resume_reset();
    }
    if (events & USB_EVENT_SUSPEND) {
        if (!connection_state()->disconnect_pending || !link_flags_test(PEER_LINKED))
            link_flags_clear(PEER_LINKED);
        usb_bus_reset(device);
        usb_suspend();
        usb_state.idle = 1;
    }
}

INTERRUPT void usb_irq(void)
{
    /* Drain pending stores before reading the controller status. */
    __asm__ volatile("ssync;");
    UsbInterrupts pending = usb_pending_events();
    UsbInterrupts enabled = enabled_events();
    unsigned bus = pending.bus & enabled.bus;
    unsigned tx = pending.tx & enabled.tx;
    unsigned rx = pending.rx & enabled.rx;
    /* Latched completions retain the device offset even when shutdown
     * has cleared the workspace. EP0 checks the active port separately. */
    UsbWorkspace *workspace = usb_state.workspace;
    UsbDevice *device =
        workspace ? &workspace->device : (UsbDevice *)offsetof(UsbWorkspace, device);
    USB_IO |= ENABLE_IO;
    bus_events(device, bus);
    if ((tx & 1) && usb_state.workspace)
        control_irq(device);
    for (unsigned endpoint = 1; endpoint <= USB_ENDPOINTS; ++endpoint) {
        if ((tx & (1u << endpoint)) && usb_state.tx_done[endpoint])
            usb_state.tx_done[endpoint](device, endpoint);
    }
    for (unsigned endpoint = 1; endpoint <= USB_ENDPOINTS; ++endpoint) {
        if ((rx & (1u << endpoint)) && usb_state.rx[endpoint])
            usb_state.rx[endpoint](device, endpoint);
    }
    __builtin_pi32v2_csync();
}

void usb_request_reset(void)
{
    p33_reset();
}
