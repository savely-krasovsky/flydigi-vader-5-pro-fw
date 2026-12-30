#include "driver/crc.h"
#include "driver/br23.h"
#include "kernel/mutex.h"

/* The CRC unit holds one calculation at a time. */
static Mutex crc_lock;

void crc_start(void)
{
    os_mutex_create(&crc_lock);
}

u16 CRC16(const void *ptr, u32 len)
{
    const uint8_t *bytes = ptr;
    os_mutex_pend(&crc_lock, 0);
    JL_CRC->REG = 0;
    while (len--)
        JL_CRC->FIFO = *bytes++;
    __builtin_pi32v2_csync();
    uint16_t result = JL_CRC->REG;
    os_mutex_post(&crc_lock);
    return result;
}
