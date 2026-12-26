#include "usb/bus.h"
#include "reconstruction/literals.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/mutex.h"
#include "system/semaphore.h"
#include "system/task_config.h"
#include "usb/mass.h"
#include "usb/media.h"

enum { SD_INSERT, SD_REMOVE, OTG_CONNECT };

void mass_wake(UsbDevice *device)
{
    /* The wake callback passes the device as an extra argument. The count
     * stays at one, so only the command word reaches the worker queue. */
    task_post_user(usb_msd_name, 1, (uint32_t)MASS_COMMAND, (uintptr_t)device);
}

void mass_shutdown(void)
{
    mass_lock_destroy();
    Semaphore *stopped = heap_zero(sizeof *stopped);
    semaphore_create(stopped, 0);
    task_post_user(usb_msd_name, 2, (uint32_t)MASS_STOP, (uintptr_t)stopped);
    semaphore_wait(stopped, 0);
    free(stopped);
    task_terminate(usb_msd_name);
}

void usb_device_dispatch(SystemEvent *event, void *context)
{
    (void)context;
    if (event->type != EVENT_DEVICE)
        return;
    unsigned action = event->device.code;
    if (event->source == SOURCE_SD0 || event->source == SOURCE_SD1) {
        if (action == SD_INSERT) {
            const char *name =
                event->source == SOURCE_SD1 ? literals.sd_names[1] : literals.sd_names[0];
            mass_close_media();
            mass_open_media(name);
        } else if (action == SD_REMOVE)
            mass_close_media();
        return;
    }
    if (event->source != SOURCE_OTG)
        return;
    const char *port = (const char *)(uintptr_t)event->device.value;
    if (*port != 's')
        return;
    if (action == OTG_CONNECT) {
        controller.usb_port = port[2] - '0';
        clock_set(literals.system_clock, 192000000);
        usb_mode(controller.usb_port, USB_HID);
        mass_notify(mass_wake);
        controller.mass_running = 1;
        mutex_create(&controller.mass_lock);
        task_launch(mass_task, usb_msd_name);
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
}
