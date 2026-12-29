#include "include_lib/btctrler/bytes.h"
#include "base/state.h"
#include "driver/br23.h"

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
    return bt_load16(packet + offset);
}

uint32_t bt_read24(const uint8_t *packet, unsigned offset)
{
    const uint8_t *field = packet + offset;
    return field[0] | field[1] << 8 | field[2] << 16;
}

uint32_t bt_read32(const uint8_t *packet, unsigned offset)
{
    return bt_load32(packet + offset);
}

void bt_reverse(const uint8_t *source, uint8_t *target, int length)
{
    bt_reverse_copy(source, target, length);
}

/* The generator gives a new number on each read. */
void random_bytes(uint8_t *data, unsigned length)
{
    while (length--)
        *data++ = RANDOM_NUMBER;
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

MODULE_STATE char bt_address_text[18];

/* The text has a separator after the last octet too, and no terminator. */
void bt_format_address(const uint8_t *address)
{
    char *out = bt_address_text;
    int i = BT_ADDRESS_BYTES;
    while (i > 0) {
        uint8_t octet = address[--i];
        *out++ = bt_hex_digit(octet >> 4);
        *out++ = bt_hex_digit(octet & 15);
        *out++ = ':';
    }
}
