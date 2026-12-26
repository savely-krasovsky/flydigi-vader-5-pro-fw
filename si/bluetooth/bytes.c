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

char bt_hex_digit(int nibble)
{
    if (nibble < 10)
        return '0' + nibble;
    nibble -= 10;
    if (nibble < 6)
        return 'A' + nibble;
    return '?';
}

char bt_address_text[18];

void bt_format_address(const uint8_t *address)
{
    /* The diagnostic buffer includes a separator after all six octets. */
    char *out = bt_address_text;
    for (int i = 5; i >= 0; --i) {
        uint8_t octet = address[i];
        *out++ = bt_hex_digit(octet >> 4);
        *out++ = bt_hex_digit(octet & 15);
        *out++ = ':';
    }
}

uint32_t bt_join24(uint8_t low, uint8_t middle, uint8_t high)
{
    return low | middle << 8 | high << 16;
}
