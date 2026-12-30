#include "usb/transfer.h"
#include "driver/cpu/br23/asm/wdt.h"
#include "driver/usb.h"
#include "kernel/task_config.h"
#include "system/os/os_api.h"
#include "usb/mass_state.h"
#include "usb/media.h"
#include "usb/endpoint.h"

#define BANK_COUNT(n) ((n) > BLOCKS_PER_BANK ? BLOCKS_PER_BANK : (n))

static bool read_sectors(uint32_t sector, uint16_t count, uint8_t bank)
{
    if (mass_ready(mass_state.storage->media) != 1)
        return false;
    dev_ioctl(mass_state.storage->media, MEDIA_SELECT, 0);
    int read = dev_bulk_read(mass_state.storage->media,
                             mass_state.storage->buffer + BANK_SIZE * bank, sector, count);
    dev_ioctl(mass_state.storage->media, MEDIA_RELEASE, 0);
    return read == (int)count;
}

/* The device reads the next bank before handing the current one to USB.
 * Even the final, zero-sector read reaches the media driver. */
void mass_read(uint32_t sector, uint16_t remaining)
{
    MassTransfer *transfer = &mass_state.transfer;
    transfer->flags &= ~MASS_READY;
    transfer->transferred = 0;
    transfer->flags &= ~MASS_WRITE;
    transfer->task = os_current_task();
    uint16_t count = BANK_COUNT(remaining);
    if (mass_ready(mass_state.storage->media) != 1) {
        mass_error(false, MASS_IO_ERROR);
        return;
    }
    dev_ioctl(mass_state.storage->media, MEDIA_SELECT, 0);
    dev_bulk_read(mass_state.storage->media, mass_state.storage->buffer, sector, count);
    dev_ioctl(mass_state.storage->media, MEDIA_RELEASE, 0);

    uint8_t bank = 0;
    while (remaining) {
        wdt_clear();
        mass_stage(sector, count, mass_state.storage->buffer + bank * BANK_SIZE);
        sector += count;
        remaining -= count;
        count = BANK_COUNT(remaining);
        /* READ(10) accounts for the next batch in dCSWDataResidue. */
        if (!mass_state.storage->reply.residue) {
            mass_state.storage->reply.status = MASS_COMMAND_FAILED;
            break;
        }
        if (mass_state.storage->reply.residue >= count * SECTOR_SIZE)
            mass_state.storage->reply.residue -= count * SECTOR_SIZE;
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
    MassTransfer *transfer = &mass_state.transfer;
    uint8_t bank = 0;
    transfer->flags &= ~MASS_READY;
    transfer->transferred = 0;
    transfer->flags |= MASS_WRITE;
    transfer->task = os_current_task();
    mass_stage(sector, BANK_COUNT(remaining), mass_state.storage->buffer);
    while (remaining) {
        wdt_clear();
        uint32_t residue = mass_state.storage->reply.residue;
        /* A depleted CSW residue ends the write without stalling EP1
         * or replacing the previously recorded media error. */
        if (!residue) {
            mass_state.storage->reply.status = MASS_COMMAND_FAILED;
            transfer->task = NULL;
            return;
        }
        uint16_t count = BANK_COUNT(remaining);
        if (residue >= count * SECTOR_SIZE)
            mass_state.storage->reply.residue = residue - count * SECTOR_SIZE;
        if (transfer->flags & MASS_READY) {
            transfer->flags &= ~MASS_READY;
            transfer->transferred = usb_g_ep_readram(0, USB_MASS_ENDPOINT, transfer->data,
                                                     transfer->count * SECTOR_SIZE);
        }
        if (!transfer->transferred) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        remaining -= count;
        bank ^= 1;
        mass_stage(sector + count, BANK_COUNT(remaining),
                   mass_state.storage->buffer + bank * BANK_SIZE);
        if (mass_ready(mass_state.storage->media) != 1) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        dev_ioctl(mass_state.storage->media, MEDIA_SELECT, 0);
        int written = dev_bulk_write(mass_state.storage->media,
                                     mass_state.storage->buffer + !bank * BANK_SIZE, sector, count);
        dev_ioctl(mass_state.storage->media, MEDIA_RELEASE, 0);
        if (written != (int)count) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        sector += count;
    }
    transfer->task = NULL;
}
