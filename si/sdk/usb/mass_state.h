#ifndef SI_USB_MASS_STATE_H
#define SI_USB_MASS_STATE_H

#include "system/device/device.h"
#include "system/os/os_api.h"
#include "usb/mass.h"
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

typedef struct {
    BulkCommand request;
    BulkStatus reply;
    uint8_t error, sense, asc, ascq;
    uint8_t ejected;
    struct device *media;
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

typedef struct {
    /* Clear READY before resetting the count, then publish direction
     * in a separate write to this shared transfer record. */
    volatile uint8_t flags;
    const char *task;
    uint16_t sector, count;
    uint8_t *data;
    unsigned transferred;
} MassTransfer;

_Static_assert(sizeof(MassTransfer) == 20 && offsetof(MassTransfer, sector) == 8 &&
                   offsetof(MassTransfer, transferred) == 16,
               "bulk transfer");

typedef struct {
    MassStorage *storage;
    uint8_t running;
    MassTransfer transfer;
    OS_MUTEX lock;
} MassState;

extern MassState mass_state;

#endif
