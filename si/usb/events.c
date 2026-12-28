#include "base/state.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "usb/bus.h"
#include "usb/mass.h"
#include "usb/mass_state.h"
#include "usb/media.h"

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
