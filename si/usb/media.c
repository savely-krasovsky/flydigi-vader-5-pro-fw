#include "usb/media.h"
#include "reconstruction/ram.h"
#include "system/mutex.h"

const DiskInquiry disk_inquiry = {0, 0x80, 2, 2, 32, {0}, "BR23    ", "UDISK           ", "1.00"};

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
