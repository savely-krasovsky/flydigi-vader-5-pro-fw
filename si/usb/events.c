#include "usb/bus.h"
#include "reconstruction/catalog.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "reconstruction/ram.h"
#include "usb/mass.h"
#include "usb/media.h"

enum { SD_INSERT, SD_REMOVE, OTG_CONNECT };

/* Both SD insertion paths and the OTG disconnect path end in short
 * jumps to the board's media and controller helpers. */
#pragma code_seg(".text.usb_disable")

void usb_disable(void)
{
    USB_CONTROL = 0;
    USB_CONTROL1 = 0;
    USB_IO = 0;
    USB_IO1 = 0;
}

void mass_open_media(const char *name)
{
    if (controller.mass && !controller.mass->media) {
        controller.mass->media = device_open(name, NULL);
        if (controller.mass->media)
            controller.mass->ejected = 0;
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
                controller.usb_port = port[2] - '0';
                clock_set(catalog.literals.system_clock, 192000000);
                usb_mode(controller.usb_port, USB_HID);
                mass_launch();
            } else {
                USB_CONTROL &= ~USB_CONNECT;
                if (mass_notify(NULL)) {
                    mass_close_media();
                    mass_shutdown();
                }
                usb_mode(controller.usb_port, 0);
                if (controller.mass_running) {
                    controller.mass_running = 0;
                    mass_shutdown();
                }
                usb_disable();
            }
            break;
        }
        case SOURCE_SD0:
            if (event->device.code == SD_INSERT) {
                mass_close_media();
                mass_open_media(catalog.literals.sd_names[0]);
            } else if (event->device.code == SD_REMOVE)
                mass_close_media();
            break;
        case SOURCE_SD1:
            if (event->device.code == SD_INSERT) {
                mass_close_media();
                mass_open_media(catalog.literals.sd_names[1]);
            } else if (event->device.code == SD_REMOVE)
                mass_close_media();
            break;
    }
}

#pragma code_seg()
