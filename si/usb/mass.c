#include "usb/mass.h"
#include "driver/br23.h"
#include "kernel/context.h"
#include "kernel/heap.h"
#include "kernel/mutex.h"
#include "kernel/semaphore.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/endpoint_config.h"
#include "usb/mass_state.h"
#include "usb/scsi.h"
#include "usb/usb_state.h"
#include <string.h>

MassState mass_state;
static const uint8_t mass_interface[] = {USB_INTERFACE(0, 2, 8, 6, 0x50, 0),
                                         USB_ENDPOINT(USB_IN | 1, USB_BULK, USB_PACKET_SIZE, 1),
                                         USB_ENDPOINT(1, USB_BULK, USB_PACKET_SIZE, 1)};

unsigned mass_notify(MassNotify notify)
{
    if (!mass_state.storage)
        return 0;
    mass_state.storage->notify = notify;
    return 1;
}

unsigned mass_configure(unsigned port, uint8_t *output, unsigned *interface)
{
    (void)port;
    memcpy(output, mass_interface, sizeof mass_interface);
    output[2] = *interface;
    usb_register_setup(*interface, mass_setup);
    usb_register_reset(*interface, mass_reset);
    ++*interface;
    return sizeof mass_interface;
}

void mass_reset(UsbDevice *device, unsigned interface)
{
    (void)device;
    (void)interface;
    USB_CONTROL |= USB_EP_DISABLE(1);
}

void mass_receive(UsbDevice *device, unsigned endpoint)
{
    (void)endpoint;
    if (mass_state.storage && mass_state.storage->notify)
        mass_state.storage->notify(device);
}

/* Shutdown waits for the worker to acknowledge a stop request. */

bool mass_launch(void)
{
    unsigned notified = mass_notify(mass_wake);
    mass_state.running = 1;
    mutex_create(&mass_state.lock);
    task_launch(mass_task, usb_msd_name);

    /* HID-only mode still starts the worker. Report whether the storage
     * interface accepted its wake callback. */
    bool attached = false;
    if (notified)
        attached = true;
    return attached;
}

int mass_shutdown(void)
{
    mass_lock_destroy();
    Semaphore *stopped = heap_zero(sizeof *stopped);
    semaphore_create(stopped, 0);
    task_post_user(usb_msd_name, 2, (uint32_t)MASS_STOP, (uintptr_t)stopped);
    semaphore_wait(stopped, 0);
    free(stopped);
    int result = task_terminate(usb_msd_name);
    return result;
}

KERNEL_RAM(core) void mass_lock_destroy(void)
{
    queue_destroy(&mass_state.lock);
}

enum { GET_MAX_LUN = 0xfe, BULK_RESET = 0xff };

unsigned mass_setup(UsbDevice *device, UsbRequest *request)
{
    switch (request->type & USB_TYPE_MASK) {
        case USB_STANDARD:
            switch (request->request) {
                case USB_GET_STATUS:
                case USB_SET_INTERFACE:
                    device->phase = USB_IDLE;
                    break;
                case USB_GET_INTERFACE: {
                    uint8_t alternate = 0;
                    usb_stage(device, request->length, &alternate, 1);
                    break;
                }
            }
            break;
        case USB_CLASS:
            if (request->request == GET_MAX_LUN) {
                uint8_t *lun = device->buffer;
                usb_open_endpoint(USB_IN | 1, USB_BULK, false, usb_bulk.tx);
                usb_open_endpoint(1, USB_BULK, true, usb_bulk.rx);
                usb_state.rx[1] = mass_receive;
                USB_CONTROL &= ~USB_EP_DISABLE(1);
                *lun = 0;
                usb_stage(device, request->length, lun, 1);
            } else if (request->request == BULK_RESET)
                device->phase = USB_IDLE;
            break;
    }
    return 0;
}

void mass_wake(UsbDevice *device)
{
    /* The wake callback passes the device as an extra argument. The count
     * stays at one, so only the command word reaches the worker queue. */
    task_post_user(usb_msd_name, 1, (uint32_t)MASS_COMMAND, (uintptr_t)device);
}

/* The mass-storage task receives up to sixteen words. The stop
 * message carries a semaphore for acknowledging task shutdown. */
typedef union {
    uint32_t words[16];
    struct {
        uint32_t type, command;
        MassPayload payload;
    };
} MassInbox;

_Static_assert(sizeof(MassInbox) == 64 && offsetof(MassInbox, command) == 4 &&
                   offsetof(MassInbox, payload) == 8,
               "USB mass-storage task message");

void mass_task(void)
{
    MassInbox message;
    for (;;) {
        if (application_wait(message.words) != MESSAGE_RECEIVED || message.type != MESSAGE_USER)
            continue;
        switch (message.command) {
            case MASS_COMMAND:
                mutex_lock(&mass_state.lock, 0);
                mass_execute(&message.payload);
                mutex_unlock(&mass_state.lock);
                break;
            case MASS_STOP:
                semaphore_post(message.payload.stopped);
                for (;;)
                    task_delay(10000);
        }
    }
}
