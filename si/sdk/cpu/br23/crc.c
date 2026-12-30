#include "driver/crc.h"
#include "driver/br23.h"
#include "kernel/mutex.h"

/* The CRC unit holds one calculation at a time. */
static Mutex crc_lock;

void crc_start(void)
{
    os_mutex_create(&crc_lock);
}

uint16_t crc16(const void *data, unsigned length)
{
    const uint8_t *bytes = data;
    os_mutex_pend(&crc_lock, 0);
    JL_CRC->REG = 0;
    while (length--)
        JL_CRC->FIFO = *bytes++;
    __builtin_pi32v2_csync();
    uint16_t result = JL_CRC->REG;
    os_mutex_post(&crc_lock);
    return result;
}

uint16_t CRC16(const void *data, unsigned length)
{
    return crc16(data, length);
}
