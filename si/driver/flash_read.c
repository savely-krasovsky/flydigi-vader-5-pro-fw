#include "driver/flash.h"
#include "driver/flash_program.h"
#include "driver/flash_state.h"
#include "driver/nor.h"
#include <string.h>

/* The direct port returns whitened bytes. Its shift register advances
 * once per byte with the CCITT polynomial. Mapped reads skip this step. */
void flash_whiten(uint16_t initial, void *data, unsigned size)
{
    uint16_t mask = initial;
    unsigned state = initial;
    uint8_t *bytes = data;
    /* Direct transfers are nonempty. Only the low 16 bits feed back
     * into the next step, at polynomial positions 12, 5 and 0. */
    for (;;) {
        *bytes++ ^= mask;
        if (!--size)
            return;
        uint16_t taps = state;
        unsigned feedback = taps >> 15;
        unsigned tap12 = (taps >> 11) ^ feedback;
        unsigned tap5 = (taps >> 4) ^ feedback;
        state =
            ((state << 1) & ~0x1021u) | feedback | ((tap12 << 12) & 0x1000) | ((tap5 << 5) & 0x20);
        mask = (uint8_t)state;
    }
}

unsigned flash_read_at(void *data, unsigned size, uint32_t offset)
{
    if (offset < spi_flash.state.map.physical) {
        mutex_lock(&spi_flash.lock, UINT32_MAX);
        nor_read(data, offset, size);
        flash_whiten(UINT16_MAX, data, size);
        mutex_unlock(&spi_flash.lock);
    } else {
        memcpy(data, flash_address(offset), size);
    }
    return size;
}

unsigned flash_read(void *data, uint32_t offset, unsigned size)
{
    flash_read_at(data, size, offset);
    return size;
}
