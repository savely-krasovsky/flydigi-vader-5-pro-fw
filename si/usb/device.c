#include "usb/device.h"
#include "base/state.h"
#include "driver/br23.h"
#include "driver/clock_switch.h"
#include "kernel/interrupt.h"
#include "usb/bus.h"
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

unsigned usb_register_reset(unsigned interface, UsbReset handler)
{
    if (interface > USB_INTERFACES)
        return 0;
    UsbWorkspace *usb = usb_state.workspace;
    if (usb) {
        uintptr_t slot = (uintptr_t)usb->reset + interface * sizeof(handler);
        *(UsbReset *)slot = handler;
    }
    return interface;
}

MODULE_STATE uint8_t connected_port;

enum { SD_INSERT, SD_REMOVE };
enum { USB_CLOCK_HZ = 192000000 };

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

static void connect(const char *port)
{
    connected_port = port[2] - '0';
    clock_set("sys", USB_CLOCK_HZ);
    usb_mode(connected_port, USB_HID);
    mass_launch();
}

static void disconnect(void)
{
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

static void card_changed(const char *name, unsigned code)
{
    if (code == SD_INSERT) {
        mass_close_media();
        mass_open_media(name);
    } else if (code == SD_REMOVE)
        mass_close_media();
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
            if (event->device.code == OTG_CONNECT)
                connect(port);
            else
                disconnect();
            break;
        }
        case SOURCE_SD0:
            card_changed("sd0", event->device.code);
            break;
        case SOURCE_SD1:
            card_changed("sd1", event->device.code);
            break;
        default:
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
