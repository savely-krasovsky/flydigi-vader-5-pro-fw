#ifndef SI_USB_MASS_H
#define SI_USB_MASS_H

#include "driver/device.h"
#include "kernel/message.h"
#include "kernel/semaphore.h"
#include "usb/interface.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* USB Mass Storage Bulk-Only Transport has no padding between its fields.
 * The command and status occupy consecutive, unpadded slots in RAM. */
typedef struct {
    uint32_t signature, tag, length;
    uint8_t flags, lun, command_length;
    uint8_t command[16];
} __attribute__((packed)) BulkCommand;

typedef struct {
    uint32_t signature, tag, residue;
    uint8_t status;
} __attribute__((packed)) BulkStatus;

typedef void (*MassNotify)(UsbDevice *device);

typedef struct {
    BulkCommand request;
    BulkStatus reply;
    uint8_t error, sense, asc, ascq;
    uint8_t ejected;
    Device *media;
    MassNotify notify;
    uint8_t *buffer;
} MassStorage;

_Static_assert(sizeof(BulkCommand) == 31 && offsetof(BulkCommand, command) == 15 &&
                   sizeof(BulkStatus) == 13 && offsetof(BulkStatus, status) == 12,
               "bulk transport");
_Static_assert(sizeof(MassStorage) == 64 && offsetof(MassStorage, reply) == 31 &&
                   offsetof(MassStorage, error) == 44 && offsetof(MassStorage, media) == 52 &&
                   offsetof(MassStorage, notify) == 56 && offsetof(MassStorage, buffer) == 60,
               "mass storage context");

enum { MASS_COMMAND = 0x81, MASS_STOP = 0x82 };
typedef union {
    UsbDevice *device;
    Semaphore *stopped;
} MassPayload;

int mass_start(void);
int mass_stop(void);
void mass_wake(UsbDevice *device);
bool mass_launch(void);
void mass_stop_worker(void);
int mass_shutdown(void);
void mass_task(void);
unsigned mass_notify(MassNotify notify);
unsigned mass_configure(unsigned port, uint8_t *output, unsigned *interface);
unsigned mass_setup(UsbDevice *device, UsbRequest *request);
void mass_reset(UsbDevice *device, unsigned interface);
void mass_receive(UsbDevice *device, unsigned endpoint);

void mass_lock_destroy(void);

#endif
