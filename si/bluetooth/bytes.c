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
