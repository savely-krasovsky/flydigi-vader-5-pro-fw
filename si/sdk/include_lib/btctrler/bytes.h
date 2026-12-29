#ifndef SI_BLUETOOTH_BYTES_H
#define SI_BLUETOOTH_BYTES_H

#include <stdint.h>

enum { BT_ADDRESS_BYTES = 6 };

void endian_change(uint8_t *data, uint16_t length);

/* The fields of a packet are little endian and can begin on any byte. */
static inline uint16_t bt_load16(const uint8_t *field)
{
    return field[0] | field[1] << 8;
}

static inline uint32_t bt_load32(const uint8_t *field)
{
    return field[0] | field[1] << 8 | field[2] << 16 | (uint32_t)field[3] << 24;
}

/* The low byte is stored before the high byte is read. */
static inline void bt_copy16(uint16_t *field, const uint8_t *wire)
{
    uint8_t *bytes = (uint8_t *)field;
    bytes[0] = wire[0];
    bytes[1] = wire[1];
}

uint16_t bt_read16(const uint8_t *packet, unsigned offset);
uint32_t bt_read24(const uint8_t *packet, unsigned offset);
uint32_t bt_read32(const uint8_t *packet, unsigned offset);

/* Forward byte copies for live packets and records. A writer may change
 * the following bytes while a previous byte is being published. */
static inline void bt_copy_octets(void *output, const void *input, unsigned count)
{
    uint8_t *to = output;
    const uint8_t *from = input;
    for (unsigned i = 0; i < count; ++i)
        to[i] = from[i];
}

static inline void bt_reverse_copy(const uint8_t *source, uint8_t *target, int length)
{
    for (int i = 0; i < length; ++i)
        target[length - 1 - i] = source[i];
}

void bt_reverse(const uint8_t *source, uint8_t *target, int length);
void random_bytes(uint8_t *data, unsigned length);
char bt_hex_digit(int nibble);
void bt_format_address(const uint8_t *address);

#endif
