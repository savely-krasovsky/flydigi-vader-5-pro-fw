#include "bluetooth/bytes.h"

void endian_change(uint8_t *data, uint16_t length)
{
    if (!length)
        return;
    uint16_t last = length - 1;
    for (unsigned i = 0; i < length / 2; i++) {
        uint8_t first = data[i], end = data[last];
        data[last--] = first;
        data[i] = end;
    }
}

uint16_t bt_read16(const uint8_t *packet, unsigned offset)
{
    const uint8_t *field = packet + offset;
    return field[0] | field[1] << 8;
}

uint32_t bt_read32(const uint8_t *packet, unsigned offset)
{
    const uint8_t *field = packet + offset;
    return field[0] | field[1] << 8 | field[2] << 16 | (uint32_t)field[3] << 24;
}

void bt_reverse(const uint8_t *source, uint8_t *target, int length)
{
    for (int i = 0; i < length; ++i)
        target[length - 1 - i] = source[i];
}

uint32_t bt_join24(uint8_t low, uint8_t middle, uint8_t high)
{
    return low | middle << 8 | high << 16;
}
