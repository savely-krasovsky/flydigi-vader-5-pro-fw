#include "usb/mass.h"
#include "driver/usb.h"
#include "kernel/context.h"
#include "kernel/heap.h"
#include "kernel/message.h"
#include "kernel/mutex.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "system/task.h"
#include "usb/control.h"
#include "usb/config.h"
#include "usb/interface.h"
#include "usb/mass_state.h"
#include "usb/media.h"
#include "usb/scsi.h"
#include "usb/usb_state.h"
#include "system/os/os_api.h"
#include <string.h>

MassState mass_state;

enum { STORAGE_CLASS = 8, SCSI_COMMANDS = 6, BULK_ONLY = 0x50 };

static const uint8_t mass_interface[] = {
    USB_INTERFACE(0, 2, STORAGE_CLASS, SCSI_COMMANDS, BULK_ONLY, 0),
    USB_ENDPOINT(USB_IN | USB_MASS_ENDPOINT, USB_BULK, USB_PACKET_SIZE, 1),
    USB_ENDPOINT(USB_MASS_ENDPOINT, USB_BULK, USB_PACKET_SIZE, 1)};

enum { SECTOR_BUFFER = 2 * BANK_SIZE };

int mass_start(void)
{
    if (mass_state.storage)
        return 0;

    mass_state.storage = zalloc(sizeof(MassStorage));
    if (!mass_state.storage)
        return -1;
    mass_state.storage->buffer = malloc(SECTOR_BUFFER);
    if (!mass_state.storage->buffer)
        return -1;
    mass_state.storage->media = NULL;
    return 0;
}

int mass_stop(void)
{
    if (mass_state.storage) {
        if (mass_state.storage->buffer) {
            free(mass_state.storage->buffer);
            mass_state.storage->buffer = NULL;
        }
        free(mass_state.storage);
        mass_state.storage = NULL;
    }
    return 0;
}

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
    usb_disable_ep(0, USB_MASS_ENDPOINT);
}

void mass_receive(UsbDevice *device, unsigned endpoint)
{
    (void)endpoint;
    if (mass_state.storage && mass_state.storage->notify)
        mass_state.storage->notify(device);
}

bool mass_launch(void)
{
    unsigned notified = mass_notify(mass_wake);
    mass_state.running = 1;
    os_mutex_create(&mass_state.lock);
    task_create(mass_task, NULL, usb_msd_name);

    /* HID-only mode still starts the worker. Report whether the storage
     * interface accepted its wake callback. */
    return notified != 0;
}

void mass_stop_worker(void)
{
    if (mass_state.running) {
        mass_state.running = 0;
        mass_shutdown();
    }
}

/* Shutdown waits for the worker to acknowledge a stop request. */
int mass_shutdown(void)
{
    mass_lock_destroy();
    Semaphore *stopped = zalloc(sizeof *stopped);
    semaphore_create(stopped, 0);
    task_post_user(usb_msd_name, 2, (uint32_t)MASS_STOP, (uintptr_t)stopped);
    semaphore_wait(stopped, 0);
    free(stopped);
    return task_kill(usb_msd_name);
}

KERNEL_RAM(core) void mass_lock_destroy(void)
{
    queue_destroy(&mass_state.lock);
}

enum { GET_MAX_LUN = 0xfe, BULK_RESET = 0xff };

static void standard_request(UsbDevice *device, const UsbRequest *request)
{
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
        default:
            break;
    }
}

/* The host asks for the number of units first, which opens the endpoints. */
static void open_storage(UsbDevice *device, const UsbRequest *request)
{
    uint8_t *lun = device->buffer;
    usb_g_ep_config(0, USB_IN | USB_MASS_ENDPOINT, USB_BULK, false, usb_bulk.tx, USB_PACKET_SIZE);
    usb_g_ep_config(0, USB_MASS_ENDPOINT, USB_BULK, true, usb_bulk.rx, USB_PACKET_SIZE);
    usb_set_completion(0, USB_MASS_ENDPOINT, mass_receive);
    usb_enable_ep(0, USB_MASS_ENDPOINT);
    *lun = 0;
    usb_stage(device, request->length, lun, 1);
}

unsigned mass_setup(UsbDevice *device, UsbRequest *request)
{
    switch (request->type & USB_TYPE_MASK) {
        case USB_STANDARD:
            standard_request(device, request);
            break;
        case USB_CLASS:
            if (request->request == GET_MAX_LUN)
                open_storage(device, request);
            else if (request->request == BULK_RESET)
                device->phase = USB_IDLE;
            break;
        default:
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

void mass_task(void *arg)
{
    (void)arg;
    MassInbox message;
    for (;;) {
        if (application_wait(message.words) != MESSAGE_RECEIVED || message.type != MESSAGE_USER)
            continue;
        switch (message.command) {
            case MASS_COMMAND:
                os_mutex_pend(&mass_state.lock, 0);
                mass_execute(&message.payload);
                os_mutex_post(&mass_state.lock);
                break;
            case MASS_STOP:
                /* The caller terminates this task. */
                semaphore_post(message.payload.stopped);
                for (;;)
                    os_time_dly(10000);
            default:
                break;
        }
    }
}
