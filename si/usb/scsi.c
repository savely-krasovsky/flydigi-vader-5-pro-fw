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
        case 3:
            mass->sense = mass->asc = mass->error;
            break;
        case 2:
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

static void request_sense(MassStorage *mass)
{
    uint8_t reply[18] = {0x70, 0, mass->sense, [7] = 10, [12] = mass->asc, mass->ascq};
    unsigned length = mass->request.length;
    if (!length) {
        mass_stall_tx();
        mass->error = MASS_PHASE_ERROR;
        mass->reply.residue = 0;
        mass->reply.status = 1;
        return;
    }
    if (length > sizeof reply)
        length = sizeof reply;
    mass_send(reply, length);
    mass->reply.residue -= length;
    mass->reply.status = 0;
}

static void report_capacity(MassStorage *mass, bool format)
{
    if (!mass_ready(mass->media)) {
        mass_error(false, MASS_NO_MEDIA);
        return;
    }
    uint32_t sectors;
    int result = device_control(mass->media, MEDIA_SECTORS, (uintptr_t)&sectors);
    if (format) {
        uint8_t reply[12] = {[3] = 8, [8] = 2, [10] = SECTOR_SIZE >> 8};
        sectors = __builtin_bswap32(sectors);
        memcpy(reply + 4, &sectors, sizeof sectors);
        mass_send(reply, sizeof reply);
        mass->reply.residue -= sizeof reply;
    } else {
        uint8_t reply[8] = {[6] = SECTOR_SIZE >> 8};
        if (!result)
            sectors = __builtin_bswap32(sectors - 1);
        memcpy(reply, &sectors, sizeof sectors);
        mass_send(reply, sizeof reply);
        mass->reply.residue = 0;
    }
    mass->reply.status = 0;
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
            reply->residue -= length;
            reply->status = 0;
            break;
        }
        case TEST_UNIT_READY:
            if (!mass_ready(mass->media)) {
                reply->status = 1;
                mass->error = MASS_NO_MEDIA;
            } else {
                reply->residue = 0;
                reply->status = 0;
            }
            break;
        case REQUEST_SENSE:
            request_sense(mass);
            break;
        case MODE_SENSE:
            mass_send(literals.mode_sense, sizeof literals.mode_sense);
            reply->residue = 0;
            reply->status = 0;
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
            reply->status = !!command[4];
            if (command[4])
                mass->error = MASS_PHASE_ERROR;
            reply->residue = 0;
            break;
        case READ_FORMAT_CAPACITIES:
        case READ_CAPACITY:
            report_capacity(mass, command[0] == READ_FORMAT_CAPACITIES);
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
    sense_code(mass);
}

static void receive_command(void)
{
    mutex_lock(&controller.mass_lock, 0);
    usb_disable_rx(1);
    MassStorage *mass = controller.mass;
    memset(&mass->request, 0, sizeof mass->request);
    if (usb_read_packet(1, (uint8_t *)&mass->request, sizeof mass->request, USB_READ_WAIT) &&
        mass->request.signature == COMMAND_SIGNATURE) {
        execute(mass);
        usb_enable_rx(1);
        mass->reply.signature = STATUS_SIGNATURE;
        mass_send((const uint8_t *)&mass->reply, sizeof mass->reply);
    } else
        usb_enable_rx(1);
    mutex_unlock(&controller.mass_lock);
}

void mass_task(void)
{
    Message message;
    for (;;) {
        if (mass_wait(&message) != MESSAGE_RECEIVED || message.type != MESSAGE_USER)
            continue;
        switch (message.arguments[0]) {
            case MASS_COMMAND:
                receive_command();
                break;
            case MASS_STOP:
                semaphore_post((Semaphore *)message.arguments[1]);
                for (;;)
                    task_delay(10000);
        }
    }
}
