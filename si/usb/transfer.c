#include "usb/media.h"
#include "reconstruction/initial.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include "system/task_config.h"
#include "system/tick.h"
#include "usb/controller.h"
#include "usb/endpoint.h"
#include <string.h>

static unsigned batch(uint16_t remaining)
{
    return remaining < BLOCKS_PER_BANK ? remaining : BLOCKS_PER_BANK;
}

static void start_transfer(MassTransfer *transfer, bool write)
{
    transfer->flags &= ~MASS_READY;
    transfer->transferred = 0;
    if (write)
        transfer->flags |= MASS_WRITE;
    else
        transfer->flags &= ~MASS_WRITE;
    transfer->task = task_current_name();
}

static bool read_sectors(uint32_t sector, unsigned count, unsigned bank)
{
    if (!mass_ready(controller.mass->media))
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
    start_transfer(transfer, false);
    unsigned count = batch(remaining);
    if (!mass_ready(controller.mass->media)) {
        mass_error(false, MASS_IO_ERROR);
        return;
    }
    device_control(controller.mass->media, MEDIA_SELECT, 0);
    device_read(controller.mass->media, controller.mass->buffer, sector, count);
    device_control(controller.mass->media, MEDIA_RELEASE, 0);

    unsigned bank = 0;
    while (remaining) {
        watchdog_feed();
        mass_stage(sector, count, controller.mass->buffer + bank * BANK_SIZE);
        sector += count;
        remaining -= count;
        count = batch(remaining);
        /* READ(10) accounts for the next batch in dCSWDataResidue. */
        if (!controller.mass->reply.residue) {
            controller.mass->reply.status = 1;
            break;
        }
        if (controller.mass->reply.residue >= count * SECTOR_SIZE)
            controller.mass->reply.residue -= count * SECTOR_SIZE;
        bank ^= 1;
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

static unsigned receive_blocks(uint8_t *data, unsigned count)
{
    enum { RX_CONTROL = 20, RX_READY = 1, RX_FLUSH = 0x10 };
    uint32_t deadline = runtime.jiffies + count * (SECTOR_SIZE / USB_PACKET_SIZE) + 1;
    unsigned done = 0;
    while (done < count * SECTOR_SIZE) {
        if ((int32_t)deadline < (int32_t)runtime.jiffies)
            return 0;
        critical_enter();
        usb_select(1);
        unsigned status = usb_read(RX_CONTROL);
        if (!(status & RX_READY)) {
            interrupt_unlock();
            continue;
        }
        uint8_t *packet = usb_take_rx(1);
        usb_write(RX_CONTROL, (status & 0x8b) | RX_FLUSH);
        interrupt_unlock();
        if (data)
            memcpy(data + done, packet, USB_PACKET_SIZE);
        done += USB_PACKET_SIZE;
    }
    return done;
}

void mass_write(uint32_t sector, uint16_t remaining)
{
    MassTransfer *transfer = &controller.mass_transfer;
    unsigned bank = 0;
    start_transfer(transfer, true);
    mass_stage(sector, batch(remaining), controller.mass->buffer);
    while (remaining) {
        watchdog_feed();
        if (!controller.mass->reply.residue) {
            controller.mass->reply.status = 1;
            break;
        }
        unsigned count = batch(remaining);
        if (controller.mass->reply.residue >= count * SECTOR_SIZE)
            controller.mass->reply.residue -= count * SECTOR_SIZE;
        if (transfer->flags & MASS_READY) {
            transfer->flags &= ~MASS_READY;
            transfer->transferred = receive_blocks(transfer->data, transfer->count);
        }
        if (!transfer->transferred) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        remaining -= count;
        mass_stage(sector + count, batch(remaining),
                   controller.mass->buffer + (bank ^ 1) * BANK_SIZE);
        if (!mass_ready(controller.mass->media)) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        device_control(controller.mass->media, MEDIA_SELECT, 0);
        int written = device_write(controller.mass->media,
                                   controller.mass->buffer + bank * BANK_SIZE, sector, count);
        device_control(controller.mass->media, MEDIA_RELEASE, 0);
        if (written != (int)count) {
            mass_error(true, MASS_IO_ERROR);
            break;
        }
        sector += count;
        bank ^= 1;
    }
    transfer->task = NULL;
}
