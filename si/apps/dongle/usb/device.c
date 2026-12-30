#include "usb/app_device.h"
#include "usb/app_hid.h"
#include "base/state.h"
#include "driver/clock.h"
#include "driver/usb.h"
#include "system/connection.h"
#include "system/event.h"
#include "state/flags.h"
#include "usb/bus.h"
#include "usb/interface.h"
#include "usb/mass.h"
#include "usb/media.h"
#include "usb/mode.h"

void usb_select_classes(uint8_t port, unsigned classes)
{
    unsigned slot = 0;
    usb_set_part(port, USB_INTERFACES, NULL);
    if (classes & USB_MASS_STORAGE) {
        mass_start();
        usb_set_part(port, slot++, mass_configure);
    }
    if (classes & USB_HID)
        usb_set_part(port, slot, hid_configure);
}

bool usb_bus_event(unsigned event)
{
    switch (event) {
        case INTRUSB_RESET_BABBLE:
            return link_flags_test(USB_HOST);
        case INTRUSB_RESUME:
            return true;
        case INTRUSB_SUSPEND:
            if (!connection_state()->disconnect_pending || !link_flags_test(PEER_LINKED))
                link_flags_clear(PEER_LINKED);
            break;
        default:
            break;
    }
    return false;
}

MODULE_STATE uint8_t connected_port;

enum { SD_INSERT, SD_REMOVE };
enum { USB_CLOCK_HZ = 192000000, USB_EVENT_PRIORITY = 2 };

static void usb_start(void)
{
    clock_set("sys", USB_CLOCK_HZ);
    usb_mode(connected_port, USB_HID);
    mass_launch();
}

static void usb_stop(void)
{
    usb_sie_disable(connected_port);
    if (mass_notify(NULL)) {
        mass_close_media();
        mass_shutdown();
    }
    usb_mode(connected_port, 0);
    mass_stop_worker();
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

static void usb_device_dispatch(SystemEvent *event, void *context)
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
                usb_start();
            } else
                usb_stop();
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

void usbstack_init(void)
{
    register_sys_event_handler(SYS_ALL_EVENT, USB_EVENT_PRIORITY, NULL, usb_device_dispatch);
    connected_port = 0;
}
