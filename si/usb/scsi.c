#include "usb/mass.h"
#include "reconstruction/literals.h"
#include "driver/board_power.h"
#include "reconstruction/ram.h"
#include "system/mutex.h"
#include "system/semaphore.h"
#include "system/task.h"
#include "usb/media.h"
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

static const struct {
    uint8_t peripheral, removable, version, format, length, reserved[3];
    char vendor[8], product[16], revision[4];
} disk_inquiry = {0, 0x80, 2, 2, 32, {0}, "BR23    ", "UDISK           ", "1.00"};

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

static void request_sense(void)
{
    unsigned length = controller.mass->request.length;
    if (!length) {
        mass_stall_tx();
        controller.mass->error = MASS_PHASE_ERROR;
        controller.mass->reply.residue = 0;
        controller.mass->reply.status = 1;
        return;
    }
    uint8_t reply[18];
    if (length > sizeof reply)
        length = sizeof reply;
    memset(reply, 0, sizeof reply);
    reply[2] = controller.mass->sense;
    reply[12] = controller.mass->asc;
    reply[13] = controller.mass->ascq;
    reply[0] = 0x70;
    reply[7] = 10;
    mass_send(reply, length);
    controller.mass->reply.residue -= length;
    controller.mass->reply.status = 0;
}

static void report_format_capacity(void)
{
    uint8_t reply[12] = {0};
    uint32_t sectors;
    if (!mass_ready(controller.mass->media)) {
        mass_error(false, MASS_NO_MEDIA);
        return;
    }
    device_control(controller.mass->media, MEDIA_SECTORS, (uintptr_t)&sectors);
    sectors = __builtin_bswap32(sectors);
    memcpy(reply + 4, &sectors, sizeof sectors);
    reply[3] = 8;
    reply[8] = 2;
    reply[10] = SECTOR_SIZE >> 8;
    mass_send(reply, sizeof reply);
    controller.mass->reply.residue -= sizeof reply;
    controller.mass->reply.status = 0;
}

static void report_capacity(void)
{
    uint32_t sectors;
    uint8_t reply[8] = {0};
    if (!mass_ready(controller.mass->media)) {
        mass_error(false, MASS_NO_MEDIA);
        return;
    }
    /* The caller expects the block count even on error. Only a
     * successful query converts it to the last LBA in wire order. */
    if (!device_control(controller.mass->media, MEDIA_SECTORS, (uintptr_t)&sectors))
        sectors = __builtin_bswap32(sectors - 1);
    memcpy(reply, &sectors, sizeof sectors);
    reply[6] = SECTOR_SIZE >> 8;
    mass_send(reply, sizeof reply);
    controller.mass->reply.residue = 0;
    controller.mass->reply.status = 0;
}

static void execute(MassStorage *mass)
{
    const BulkCommand *request = &mass->request;
    const uint8_t *command = request->command;
    BulkStatus *reply = &mass->reply;
    reply->tag = request->tag;
    reply->residue = request->length;
    switch (command[0]) {
        case INQUIRY: {
            unsigned length = request->length;
            if (length > sizeof disk_inquiry)
                length = sizeof disk_inquiry;
            mass_send((const uint8_t *)&disk_inquiry, length);
            controller.mass->reply.residue -= length;
            controller.mass->reply.status = 0;
            break;
        }
        case TEST_UNIT_READY:
            if (!mass_ready(mass->media)) {
                controller.mass->reply.status = 1;
                controller.mass->error = MASS_NO_MEDIA;
            } else {
                controller.mass->reply.residue = 0;
                controller.mass->reply.status = 0;
            }
            break;
        case REQUEST_SENSE:
            request_sense();
            break;
        case MODE_SENSE:
            mass_send(literals.mode_sense, sizeof literals.mode_sense);
            controller.mass->reply.residue = 0;
            controller.mass->reply.status = 0;
            break;
        case START_STOP:
            if (mass->media)
                mass->ejected = !command[4];
            reply->residue = 0;
            reply->status = 0;
            break;
        case VERIFY_10:
            reply->residue = 0;
            reply->status = 0;
            break;
        case PREVENT_REMOVAL:
            reply->status = 0;
            if (command[4]) {
                mass->error = MASS_PHASE_ERROR;
                reply->status = 1;
            }
            reply->residue = 0;
            break;
        case READ_CAPACITY:
            report_capacity();
            break;
        case READ_FORMAT_CAPACITIES:
            report_format_capacity();
            break;
        case READ_10:
        case WRITE_10: {
            uint32_t sector = mass_read_be32(command + 2);
            uint16_t count = ((uint16_t)command[7] << 8) | command[8];
            if (command[0] == READ_10)
                mass_read(sector, count);
            else
                mass_write(sector, count);
            break;
        }
        case 0xfb:
        case 0xfc:
        case 0xfd:
            board_boot_service();
            break;
        default:
            mass_error(false, request->flags & USB_IN ? MASS_UNSUPPORTED_IN : MASS_UNSUPPORTED_OUT);
            break;
    }
    sense_code(controller.mass);
}

static void receive_command(void)
{
    mutex_lock(&controller.mass_lock, 0);
    usb_disable_rx(1);
    /* USB and block-device callbacks can replace the active context.
     * Invalidate the old signature before clearing the command block. */
    controller.mass->request.signature = 0;
    memset(&controller.mass->request, 0, sizeof(BulkCommand));
    if (usb_read_packet(1, (uint8_t *)&controller.mass->request, sizeof(BulkCommand),
                        USB_READ_WAIT) &&
        controller.mass->request.signature == COMMAND_SIGNATURE) {
        execute(controller.mass);
        usb_enable_rx(1);
        controller.mass->reply.signature = STATUS_SIGNATURE;
        mass_send((const uint8_t *)&controller.mass->reply, sizeof(BulkStatus));
    } else
        usb_enable_rx(1);
    mutex_unlock(&controller.mass_lock);
}

/* The mass-storage task receives up to sixteen words. The stop
 * message carries a semaphore for acknowledging task shutdown. */
typedef union {
    uint32_t words[16];
    struct {
        uint32_t type, command;
        Semaphore *stopped;
    };
} MassInbox;

_Static_assert(sizeof(MassInbox) == 64 && offsetof(MassInbox, command) == 4 &&
                   offsetof(MassInbox, stopped) == 8,
               "USB mass-storage task message");

void mass_task(void)
{
    MassInbox message;
    for (;;) {
        if (mass_wait(message.words) != MESSAGE_RECEIVED || message.type != MESSAGE_USER)
            continue;
        switch (message.command) {
            case MASS_COMMAND:
                receive_command();
                break;
            case MASS_STOP:
                semaphore_post(message.stopped);
                for (;;)
                    task_delay(10000);
        }
    }
}
