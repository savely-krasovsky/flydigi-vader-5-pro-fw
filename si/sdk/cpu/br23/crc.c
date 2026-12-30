#include "driver/crc.h"
#include "driver/br23.h"
#include "kernel/mutex.h"

/* The CRC unit holds one calculation at a time. */
static Mutex crc_lock;

void crc_start(void)
{
    mutex_create(&crc_lock);
}

uint16_t crc16(const void *data, unsigned length)
{
    const uint8_t *bytes = data;
    mutex_lock(&crc_lock, 0);
    JL_CRC->REG = 0;
    while (length--)
        JL_CRC->FIFO = *bytes++;
    __builtin_pi32v2_csync();
    uint16_t result = JL_CRC->REG;
    mutex_unlock(&crc_lock);
    return result;
}
