#include "usb/device.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/clock_switch.h"
#include "kernel/interrupt.h"
#include "usb/bus.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/mass.h"
#include "usb/mass_state.h"
#include "usb/media.h"
#include "usb/mode.h"
#include "usb/usb_state.h"
#include <string.h>

/* Both registration functions accept slot five, one beyond the dispatch
 * table. */

unsigned usb_register_setup(unsigned interface, UsbHandler handler)
{
    if (interface > USB_INTERFACES)
        return 0;
    UsbWorkspace *usb = usb_state.workspace;
    if (usb) {
        uintptr_t slot = (uintptr_t)usb->handlers + interface * sizeof(handler);
        *(UsbHandler *)slot = handler;
    }
    return interface;
}

uint8_t *usb_stage(UsbDevice *device, unsigned requested, const void *data, unsigned size)
{
    device->phase = USB_DATA_IN;
    uint8_t *buffer = device->buffer;
    device->remaining = requested;
    device->cursor = buffer;
    if (device->remaining > size) {
        device->remaining = size;
        device->send_zero = 1;
    } else {
        device->send_zero = 0;
    }
    if (buffer != data && device->remaining)
        memcpy(buffer, data, device->remaining);
    return buffer;
}

MODULE_STATE uint8_t connected_port;

enum { SD_INSERT, SD_REMOVE };

/* Both SD insertion paths and the OTG disconnect path end in short
 * jumps to the board's media and controller helpers. */

void usb_disable(void)
{
    USB_CONTROL = 0;
    USB_CONTROL1 = 0;
    USB_IO = 0;
    USB_IO1 = 0;
}

void mass_open_media(const char *name)
{
    if (mass_state.storage && !mass_state.storage->media) {
        mass_state.storage->media = device_open(name, NULL);
        if (mass_state.storage->media)
            mass_state.storage->ejected = 0;
    }
}

void usb_device_dispatch(SystemEvent *event, void *context)
{
    (void)context;
    if (event->type != EVENT_DEVICE)
        return;

    switch (event->source) {
        case SOURCE_OTG: {
            const char *port = (const char *)(uintptr_t)event->device.value;
            if (*port != 's')
                return;
            if (event->device.code == OTG_CONNECT) {
                connected_port = port[2] - '0';
                clock_set("sys", 192000000);
                usb_mode(connected_port, USB_HID);
                mass_launch();
            } else {
                USB_CONTROL &= ~USB_CONNECT;
                if (mass_notify(NULL)) {
                    mass_close_media();
                    mass_shutdown();
                }
                usb_mode(connected_port, 0);
                if (mass_state.running) {
                    mass_state.running = 0;
                    mass_shutdown();
                }
                usb_disable();
            }
            break;
        }
        case SOURCE_SD0:
            if (event->device.code == SD_INSERT) {
                mass_close_media();
                mass_open_media("sd0");
            } else if (event->device.code == SD_REMOVE)
                mass_close_media();
            break;
        case SOURCE_SD1:
            if (event->device.code == SD_INSERT) {
                mass_close_media();
                mass_open_media("sd1");
            } else if (event->device.code == SD_REMOVE)
                mass_close_media();
            break;
    }
}

void usb_events_reset(void)
{
    connected_port = 0;
}

void usb_write_power(unsigned value)
{
    critical_enter();
    usb_write(USB_POWER, value);
    interrupt_unlock();
}

void usb_enable_events(unsigned mask)
{
    critical_enter();
    usb_write(USB_INTRUSBE, mask);
    interrupt_unlock();
}

unsigned usb_read_power(void)
{
    critical_enter();
    unsigned value = usb_read(USB_POWER);
    interrupt_unlock();
    return value;
}
