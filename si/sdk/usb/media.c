#include "usb/media.h"
#include "driver/usb.h"
#include "system/os/os_api.h"
#include "usb/endpoint.h"
#include "usb/mass_state.h"

const DiskInquiry disk_inquiry = {0, 0x80, 2, 2, 32, {0}, "BR23    ", "UDISK           ", "1.00"};

void mass_open_media(const char *name)
{
    if (mass_state.storage && !mass_state.storage->media) {
        mass_state.storage->media = dev_open(name, NULL);
        if (mass_state.storage->media)
            mass_state.storage->ejected = 0;
    }
}

void mass_close_media(void)
{
    os_mutex_pend(&mass_state.lock, 0);
    if (mass_state.storage && mass_state.storage->media) {
        dev_close(mass_state.storage->media);
        mass_state.storage->media = NULL;
    }
    os_mutex_post(&mass_state.lock);
}

unsigned mass_ready(struct device *media)
{
    unsigned online = 0;
    if (!media)
        return 0;
    dev_ioctl(media, MEDIA_ONLINE, (uintptr_t)&online);
    if (!online)
        return 0;
    return !mass_state.storage->media || !mass_state.storage->ejected;
}

void mass_stage(uint16_t sector, uint16_t count, uint8_t *data)
{
    if (count) {
        MassTransfer *transfer = &mass_state.transfer;
        transfer->sector = sector;
        transfer->count = count;
        transfer->data = data;
        transfer->flags |= MASS_READY;
    }
}

MassResult mass_stall_tx(void)
{
    enum { SEND_STALL = 1u << 4 };
    usb_write_txcsr(0, USB_MASS_ENDPOINT, SEND_STALL);
    return MASS_COMMAND_FAILED;
}

unsigned mass_send(const uint8_t *data, unsigned length)
{
    return usb_g_ep_write(0, USB_MASS_ENDPOINT, data, length);
}

uint32_t mass_read_be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

void mass_error(bool out, uint8_t error)
{
    enum { SEND_STALL = 1u << 5 };
    /* Mark failure before halting EP1. The active storage context
     * can change while the controller services the stall. */
    MassResult status = MASS_COMMAND_FAILED;
    mass_state.storage->reply.status = status;
    if (out)
        usb_write_rxcsr(0, USB_MASS_ENDPOINT, SEND_STALL);
    else
        status = mass_stall_tx();
    mass_state.storage->reply.residue = 0;
    mass_state.storage->reply.status = status;
    mass_state.storage->error = error;
}
