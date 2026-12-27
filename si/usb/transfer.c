#include "usb/media.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "system/task_config.h"
#include "usb/endpoint.h"

#define BANK_COUNT(n) ((n) > BLOCKS_PER_BANK ? BLOCKS_PER_BANK : (n))

static bool read_sectors(uint32_t sector, uint16_t count, uint8_t bank)
{
    if (mass_ready(controller.mass->media) != 1)
        return false;
    device_control(controller.mass->media, MEDIA_SELECT, 0);
    int read = device_read(controller.mass->media, controller.mass->buffer + BANK_SIZE * bank,
                           sector, count);
    device_control(controller.mass->media, MEDIA_RELEASE, 0);
    return read == (int)count;
}

/* The device reads the next bank before handing the current one to USB.
 * Even the final, zero-sector read reaches the media driver. */
void mass_read(uint32_t sector, uint16_t remaining)
{
    MassTransfer *transfer = &controller.mass_transfer;
    transfer->flags &= ~MASS_READY;
    transfer->transferred = 0;
    transfer->flags &= ~MASS_WRITE;
    transfer->task = task_current_name();
    uint16_t count = BANK_COUNT(remaining);
    if (mass_ready(controller.mass->media) != 1) {
        mass_error(false, MASS_IO_ERROR);
        return;
    }
    device_control(controller.mass->media, MEDIA_SELECT, 0);
    device_read(controller.mass->media, controller.mass->buffer, sector, count);
    device_control(controller.mass->media, MEDIA_RELEASE, 0);

    uint8_t bank = 0;
    while (remaining) {
        watchdog_feed();
        mass_stage(sector, count, controller.mass->buffer + bank * BANK_SIZE);
        sector += count;
        remaining -= count;
        count = BANK_COUNT(remaining);
        /* READ(10) accounts for the next batch in dCSWDataResidue. */
        if (!controller.mass->reply.residue) {
            controller.mass->reply.status = MASS_COMMAND_FAILED;
            break;
        }
        if (controller.mass->reply.residue >= count * SECTOR_SIZE)
            controller.mass->reply.residue -= count * SECTOR_SIZE;
        bank = !bank;
        if (!read_sectors(sector, count, bank)) {
            mass_error(false, MASS_IO_ERROR);
            break;
        }
        if (transfer->flags & MASS_READY) {
            transfer->flags &= ~MASS_READY;
            transfer->transferred = mass_send(transfer->data, transfer->count * SECTOR_SIZE);
        }
        if (!transfer->transferred) {
            mass_error(false, MASS_IO_ERROR);
            break;
        }
    }
    transfer->task = NULL;
}

void mass_write(uint32_t sector, uint16_t remaining)
{
    MassTransfer *transfer = &controller.mass_transfer;
    uint8_t bank = 0;
    transfer->flags &= ~MASS_READY;
    transfer->transferred = 0;
    transfer->flags |= MASS_WRITE;
    transfer->task = task_current_name();
    mass_stage(sector, BANK_COUNT(remaining), controller.mass->buffer);
    while (remaining) {
        watchdog_feed();
        uint32_t residue = controller.mass->reply.residue;
        /* A depleted CSW residue ends the write without stalling EP1
         * or replacing the previously recorded media error. */
        if (!residue) {
            controller.mass->reply.status = MASS_COMMAND_FAILED;
            transfer->task = NULL;
            return;
        }
        uint16_t count = BANK_COUNT(remaining);
        if (residue >= count * SECTOR_SIZE)
            controller.mass->reply.residue = residue - count * SECTOR_SIZE;
        if (transfer->flags & MASS_READY) {
            transfer->flags &= ~MASS_READY;
            transfer->transferred =
                usb_read_blocks(1, transfer->data, transfer->count * SECTOR_SIZE);
        }
        if (!transfer->transferred) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        remaining -= count;
        bank ^= 1;
        mass_stage(sector + count, BANK_COUNT(remaining),
                   controller.mass->buffer + bank * BANK_SIZE);
        if (mass_ready(controller.mass->media) != 1) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        device_control(controller.mass->media, MEDIA_SELECT, 0);
        int written = device_write(controller.mass->media,
                                   controller.mass->buffer + !bank * BANK_SIZE, sector, count);
        device_control(controller.mass->media, MEDIA_RELEASE, 0);
        if (written != (int)count) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        sector += count;
    }
    transfer->task = NULL;
}
