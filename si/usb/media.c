#include "usb/media.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "system/mutex.h"
#include "usb/endpoint.h"

const struct {
    uint8_t peripheral, removable, version, format, length, reserved[3];
    char vendor[8], product[16], revision[4];
} disk_inquiry = {0, 0x80, 2, 2, 32, {0}, "BR23    ", "UDISK           ", "1.00"};

_Static_assert(sizeof disk_inquiry == sizeof catalog.disk_inquiry, "USB mass storage inquiry");

void mass_open_media(const char *name)
{
    if (controller.mass && !controller.mass->media) {
        controller.mass->media = device_open(name, NULL);
        if (controller.mass->media)
            controller.mass->ejected = 0;
    }
}

void mass_close_media(void)
{
    mutex_lock(&controller.mass_lock, 0);
    if (controller.mass && controller.mass->media) {
        device_close(controller.mass->media);
        controller.mass->media = NULL;
    }
    mutex_unlock(&controller.mass_lock);
}

unsigned mass_ready(Device *media)
{
    unsigned online = 0;
    if (!media)
        return 0;
    device_control(media, MEDIA_ONLINE, (uintptr_t)&online);
    if (!online)
        return 0;
    return !controller.mass->media || !controller.mass->ejected;
}

void mass_stall_tx(void)
{
    enum { SEND_STALL = 1u << 4 };
    usb_write_tx_csr(1, SEND_STALL);
}

void mass_error(bool out, uint8_t error)
{
    enum { SEND_STALL = 1u << 5 };
    controller.mass->reply.status = 1;
    if (out)
        usb_write_rx_csr(1, SEND_STALL);
    else
        mass_stall_tx();
    controller.mass->reply.residue = 0;
    controller.mass->reply.status = 1;
    controller.mass->error = error;
}

uint32_t mass_read_be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

void mass_stage(uint16_t sector, uint16_t count, uint8_t *data)
{
    if (count) {
        MassTransfer *transfer = &controller.mass_transfer;
        transfer->sector = sector;
        transfer->count = count;
        transfer->data = data;
        transfer->flags |= MASS_READY;
    }
}
