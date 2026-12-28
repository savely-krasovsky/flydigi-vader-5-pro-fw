#include "usb/media.h"
#include "kernel/mutex.h"
#include "usb/mass_state.h"

const DiskInquiry disk_inquiry = {0, 0x80, 2, 2, 32, {0}, "BR23    ", "UDISK           ", "1.00"};

void mass_close_media(void)
{
    mutex_lock(&mass_state.lock, 0);
    if (mass_state.storage && mass_state.storage->media) {
        device_close(mass_state.storage->media);
        mass_state.storage->media = NULL;
    }
    mutex_unlock(&mass_state.lock);
}

unsigned mass_ready(Device *media)
{
    unsigned online = 0;
    if (!media)
        return 0;
    device_control(media, MEDIA_ONLINE, (uintptr_t)&online);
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
