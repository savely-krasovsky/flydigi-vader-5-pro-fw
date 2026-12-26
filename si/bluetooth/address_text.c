#include "bluetooth/bytes.h"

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
    int i = 6;
    while (i > 0) {
        uint8_t octet = address[--i];
        *out++ = bt_hex_digit(octet >> 4);
        *out++ = bt_hex_digit(octet & 15);
        *out++ = ':';
    }
}
