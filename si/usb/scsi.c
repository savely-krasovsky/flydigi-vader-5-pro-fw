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
            mass->sense = 5;
            mass->asc = 0x24;
            break;
        case 5:
        case MASS_NO_MEDIA:
            mass->sense = 2;
            mass->asc = 0x3a;
            break;
        case 6:
            mass->sense = 11;
            mass->asc = 0x20;
            break;
        default:
            return;
    }
    mass->ascq = 0;
}

static void request_sense(unsigned length)
{
    uint8_t reply[18];
    unsigned count = length < sizeof reply ? length : sizeof reply;
    if (!length) {
        MassResult status = mass_stall_tx();
        mass_state.storage->error = MASS_PHASE_ERROR;
        mass_state.storage->reply.residue = 0;
        mass_state.storage->reply.status = status;
        return;
    }
    memset(reply, 0, sizeof reply);
    reply[2] = mass_state.storage->sense;
    reply[12] = mass_state.storage->asc;
    reply[13] = mass_state.storage->ascq;
    reply[0] = 0x70;
    reply[7] = 10;
    mass_send(reply, count);
    mass_state.storage->reply.residue -= count;
    mass_state.storage->reply.status = MASS_COMMAND_PASSED;
}

static void report_format_capacity(void)
{
    uint8_t reply[12] = {0};
    uint32_t sectors;
    if (!mass_ready(mass_state.storage->media)) {
        mass_error(false, MASS_NO_MEDIA);
        return;
    }
    device_control(mass_state.storage->media, MEDIA_SECTORS, (uintptr_t)&sectors);
    sectors = __builtin_bswap32(sectors);
    memcpy(reply + 4, &sectors, sizeof sectors);
    reply[3] = 8;
    reply[8] = 2;
    reply[10] = SECTOR_SIZE >> 8;
    mass_send(reply, sizeof reply);
    mass_state.storage->reply.residue -= sizeof reply;
    mass_state.storage->reply.status = MASS_COMMAND_PASSED;
}

static void report_capacity(void)
{
    uint32_t sectors;
    uint8_t reply[8] = {0};
    if (!mass_ready(mass_state.storage->media)) {
        mass_error(false, MASS_NO_MEDIA);
        return;
    }
    /* The caller expects the block count even on error. Only a
     * successful query converts it to the last LBA in wire order. */
    if (!device_control(mass_state.storage->media, MEDIA_SECTORS, (uintptr_t)&sectors))
        sectors = __builtin_bswap32(sectors - 1);
    memcpy(reply, &sectors, sizeof sectors);
    reply[6] = SECTOR_SIZE >> 8;
    mass_send(reply, sizeof reply);
    mass_state.storage->reply.residue = 0;
    mass_state.storage->reply.status = MASS_COMMAND_PASSED;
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
    }
    switch (operation) {
        case INQUIRY: {
            if (length > sizeof disk_inquiry)
                length = sizeof disk_inquiry;
            mass_send((const uint8_t *)&disk_inquiry, length);
            mass_state.storage->reply.residue -= length;
            mass_state.storage->reply.status = MASS_COMMAND_PASSED;
            break;
        }
        case TEST_UNIT_READY:
            if (!mass_ready(mass->media)) {
                mass_state.storage->reply.status = MASS_COMMAND_FAILED;
                mass_state.storage->error = MASS_NO_MEDIA;
            } else {
                mass_state.storage->reply.residue = 0;
                mass_state.storage->reply.status = MASS_COMMAND_PASSED;
            }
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
        case READ_10: {
            uint32_t sector = mass_read_be32(command + 2);
            uint16_t count = ((uint16_t)command[7] << 8) | command[8];
            mass_read(sector, count);
            break;
        }
        case WRITE_10: {
            uint32_t sector = mass_read_be32(command + 2);
            uint16_t count = ((uint16_t)command[7] << 8) | command[8];
            mass_write(sector, count);
            break;
        }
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
    usb_disable_rx(1);
    /* USB and block-device callbacks can replace the active context.
     * Invalidate the old signature before clearing the command block. */
    mass_state.storage->request.signature = 0;
    memset(&mass_state.storage->request, 0, sizeof(BulkCommand));
    if (usb_read_packet(1, (uint8_t *)&mass_state.storage->request, sizeof(BulkCommand),
                        USB_READ_WAIT) &&
        mass_state.storage->request.signature == COMMAND_SIGNATURE) {
        execute_scsi(mass_state.storage);
        usb_enable_rx(1);
        mass_state.storage->reply.signature = STATUS_SIGNATURE;
        mass_send((const uint8_t *)&mass_state.storage->reply, sizeof(BulkStatus));
    } else
        usb_enable_rx(1);
}
