#ifndef SI_USB_MEDIA_H
#define SI_USB_MEDIA_H

#include "system/device.h"

enum { MEDIA_SELECT = 39, MEDIA_RELEASE = 40, MEDIA_SECTORS = 103, MEDIA_ONLINE = 108 };
enum { SECTOR_SIZE = 512, BLOCKS_PER_BANK = 4, BANK_SIZE = SECTOR_SIZE * BLOCKS_PER_BANK };
enum { MASS_WRITE = 1, MASS_READY = 2 };
typedef enum { MASS_COMMAND_PASSED, MASS_COMMAND_FAILED } MassResult;

enum {
    MASS_UNSUPPORTED_IN = 0,
    MASS_UNSUPPORTED_OUT = 1,
    MASS_PHASE_ERROR = 2,
    MASS_IO_ERROR = 3,
    MASS_NO_MEDIA = 15
};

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

void mass_read(uint32_t sector, uint16_t remaining);
void mass_write(uint32_t sector, uint16_t remaining);
void mass_lock_destroy(void);
void mass_open_media(const char *name);
void mass_close_media(void);
unsigned mass_ready(Device *media);
unsigned mass_send(const uint8_t *data, unsigned length);
MassResult mass_stall_tx(void);
void mass_error(bool out, uint8_t error);
uint32_t mass_read_be32(const uint8_t *bytes);
void mass_stage(uint16_t sector, uint16_t count, uint8_t *data);

typedef struct {
    uint8_t peripheral, removable, version, format, length, reserved[3];
    char vendor[8], product[16], revision[4];
} DiskInquiry;

_Static_assert(sizeof(DiskInquiry) == 36, "SCSI inquiry data");
extern const DiskInquiry disk_inquiry;

#endif
