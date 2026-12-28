#include "usb/scsi.h"
#include "driver/boot.h"
#include "usb/endpoint_config.h"
#include "usb/mass.h"
#include "usb/mass_state.h"
#include "usb/media.h"
#include "usb/receive.h"
#include "usb/transfer.h"
#include <string.h>

enum {
    TEST_UNIT_READY = 0,
    REQUEST_SENSE = 3,
    INQUIRY = 0x12,
    MODE_SENSE = 0x1a,
    START_STOP = 0x1b,
    PREVENT_REMOVAL = 0x1e,
    READ_FORMAT_CAPACITIES = 0x23,
    READ_CAPACITY = 0x25,
    READ_10 = 0x28,
    WRITE_10 = 0x2a,
    VERIFY_10 = 0x2f
};
enum { COMMAND_SIGNATURE = 0x43425355, STATUS_SIGNATURE = 0x53425355 };
enum { SENSE_NOT_READY = 2, SENSE_ILLEGAL_REQUEST = 5, SENSE_ABORTED_COMMAND = 11 };
/* The additional code that goes with each sense key above. */
enum { INVALID_FIELD = 0x24, MEDIUM_NOT_PRESENT = 0x3a, INVALID_OPERATION = 0x20 };

/* The replies as a host reads them. Numbers are big-endian. */
typedef struct {
    uint8_t response, segment, sense, information[4], additional_length;
    uint8_t specific[4], asc, ascq, unused[4];
} SenseData;

typedef struct {
    uint8_t reserved[3], list_length;
    uint32_t sectors;
    uint8_t descriptor, sector_size[3];
} FormatCapacity;

typedef struct {
    uint32_t last_sector;
    uint8_t sector_size[4];
} Capacity;

_Static_assert(sizeof(SenseData) == 18 && offsetof(SenseData, asc) == 12, "sense data");
_Static_assert(sizeof(FormatCapacity) == 12 && offsetof(FormatCapacity, sector_size) == 9,
               "format capacities");
_Static_assert(sizeof(Capacity) == 8, "capacity");

static const uint8_t mode_sense[] = {3, 0, 0, 0};

static void sense_code(MassStorage *mass)
{
    switch (mass->error) {
        case 0:
        case MASS_IO_ERROR:
            mass->sense = mass->error;
            mass->asc = mass->error;
            break;
        case MASS_PHASE_ERROR:
            mass->sense = SENSE_ILLEGAL_REQUEST;
            mass->asc = INVALID_FIELD;
            break;
        case 5:
        case MASS_NO_MEDIA:
            mass->sense = SENSE_NOT_READY;
            mass->asc = MEDIUM_NOT_PRESENT;
            break;
        case 6:
            mass->sense = SENSE_ABORTED_COMMAND;
            mass->asc = INVALID_OPERATION;
            break;
        default:
            return;
    }
    mass->ascq = 0;
}

static void request_sense(unsigned length)
{
    enum { CURRENT_ERROR = 0x70 };
    SenseData reply;
    unsigned count = length < sizeof reply ? length : sizeof reply;
    if (!length) {
        MassResult status = mass_stall_tx();
        mass_state.storage->error = MASS_PHASE_ERROR;
        mass_state.storage->reply.residue = 0;
        mass_state.storage->reply.status = status;
        return;
    }
    memset(&reply, 0, sizeof reply);
    reply.sense = mass_state.storage->sense;
    reply.asc = mass_state.storage->asc;
    reply.ascq = mass_state.storage->ascq;
    reply.response = CURRENT_ERROR;
    reply.additional_length = sizeof reply - offsetof(SenseData, specific);
    mass_send((const uint8_t *)&reply, count);
    mass_state.storage->reply.residue -= count;
    mass_state.storage->reply.status = MASS_COMMAND_PASSED;
}

static void report_format_capacity(void)
{
    enum { FORMATTED_MEDIA = 2 };
    FormatCapacity reply;
    memset(&reply, 0, sizeof reply);
    uint32_t sectors;
    if (!mass_ready(mass_state.storage->media)) {
        mass_error(false, MASS_NO_MEDIA);
        return;
    }
    device_control(mass_state.storage->media, MEDIA_SECTORS, (uintptr_t)&sectors);
    reply.sectors = __builtin_bswap32(sectors);
    reply.list_length = sizeof reply - offsetof(FormatCapacity, sectors);
    reply.descriptor = FORMATTED_MEDIA;
    reply.sector_size[1] = SECTOR_SIZE >> 8;
    mass_send((const uint8_t *)&reply, sizeof reply);
    mass_state.storage->reply.residue -= sizeof reply;
    mass_state.storage->reply.status = MASS_COMMAND_PASSED;
}

static void report_capacity(void)
{
    uint32_t sectors;
    Capacity reply;
    memset(&reply, 0, sizeof reply);
    if (!mass_ready(mass_state.storage->media)) {
        mass_error(false, MASS_NO_MEDIA);
        return;
    }
    /* The caller expects the block count even on error. Only a
     * successful query converts it to the last LBA in wire order. */
    if (!device_control(mass_state.storage->media, MEDIA_SECTORS, (uintptr_t)&sectors))
        sectors = __builtin_bswap32(sectors - 1);
    reply.last_sector = sectors;
    reply.sector_size[2] = SECTOR_SIZE >> 8;
    mass_send((const uint8_t *)&reply, sizeof reply);
    mass_state.storage->reply.residue = 0;
    mass_state.storage->reply.status = MASS_COMMAND_PASSED;
}

static void inquire(uint32_t length)
{
    if (length > sizeof disk_inquiry)
        length = sizeof disk_inquiry;
    mass_send((const uint8_t *)&disk_inquiry, length);
    mass_state.storage->reply.residue -= length;
    mass_state.storage->reply.status = MASS_COMMAND_PASSED;
}

static void test_unit(const MassStorage *mass)
{
    if (!mass_ready(mass->media)) {
        mass_state.storage->reply.status = MASS_COMMAND_FAILED;
        mass_state.storage->error = MASS_NO_MEDIA;
    } else {
        mass_state.storage->reply.residue = 0;
        mass_state.storage->reply.status = MASS_COMMAND_PASSED;
    }
}

/* READ(10) and WRITE(10) name a sector and a number of them. */
static uint16_t sector_count(const uint8_t *command)
{
    return ((uint16_t)command[7] << 8) | command[8];
}

static void execute_scsi(MassStorage *mass)
{
    const BulkCommand *request = &mass->request;
    const uint8_t *command = request->command;
    BulkStatus *reply = &mass->reply;
    reply->tag = request->tag;
    uint32_t length = mass->request.length;
    reply->residue = length;
    unsigned operation = command[0];
    switch (operation) {
        case 0xfb:
        case 0xfc:
        case 0xfd:
            board_boot_service();
        default:
            break;
    }
    switch (operation) {
        case INQUIRY:
            inquire(length);
            break;
        case TEST_UNIT_READY:
            test_unit(mass);
            break;
        case VERIFY_10:
            reply->residue = 0;
            reply->status = MASS_COMMAND_PASSED;
            break;
        case PREVENT_REMOVAL:
            reply->status = MASS_COMMAND_PASSED;
            if (command[4]) {
                mass->error = MASS_PHASE_ERROR;
                reply->status = MASS_COMMAND_FAILED;
            }
            reply->residue = 0;
            break;
        case REQUEST_SENSE:
            request_sense(length);
            break;
        case MODE_SENSE:
            mass_send(mode_sense, sizeof mode_sense);
            mass_state.storage->reply.residue = 0;
            mass_state.storage->reply.status = MASS_COMMAND_PASSED;
            break;
        case READ_10:
            mass_read(mass_read_be32(command + 2), sector_count(command));
            break;
        case WRITE_10:
            mass_write(mass_read_be32(command + 2), sector_count(command));
            break;
        case READ_CAPACITY:
            report_capacity();
            break;
        case READ_FORMAT_CAPACITIES:
            report_format_capacity();
            break;
        case START_STOP:
            if (mass->media)
                mass->ejected = !command[4];
            reply->residue = 0;
            reply->status = MASS_COMMAND_PASSED;
            break;
        default:
            mass_error(false, request->flags & USB_IN ? MASS_UNSUPPORTED_IN : MASS_UNSUPPORTED_OUT);
            break;
    }
    sense_code(mass_state.storage);
}

void mass_execute(const MassPayload *payload)
{
    /* The SDK can pass a device with the command. SI has one USB port
     * and queues only the command word, so the payload is never read. */
    (void)payload;
    usb_disable_rx(USB_MASS_ENDPOINT);
    /* USB and block-device callbacks can replace the active context.
     * Invalidate the old signature before clearing the command block. */
    mass_state.storage->request.signature = 0;
    memset(&mass_state.storage->request, 0, sizeof(BulkCommand));
    if (usb_read_packet(USB_MASS_ENDPOINT, (uint8_t *)&mass_state.storage->request,
                        sizeof(BulkCommand), USB_READ_WAIT) &&
        mass_state.storage->request.signature == COMMAND_SIGNATURE) {
        execute_scsi(mass_state.storage);
        usb_enable_rx(USB_MASS_ENDPOINT);
        mass_state.storage->reply.signature = STATUS_SIGNATURE;
        mass_send((const uint8_t *)&mass_state.storage->reply, sizeof(BulkStatus));
    } else
        usb_enable_rx(USB_MASS_ENDPOINT);
}
