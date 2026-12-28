#ifndef SI_BLUETOOTH_BYTES_H
#define SI_BLUETOOTH_BYTES_H

#include <stdint.h>

/* The controller SDK calls this entry point by name. */
void endian_change(uint8_t *data, uint16_t length);

/* LMP parameters can begin on any byte. The controller also provides
 * out-of-line readers taking a packet and an explicit field offset. */
static inline uint16_t bt_load16(const uint8_t *field)
{
    return field[0] | field[1] << 8;
}

static inline uint32_t bt_load32(const uint8_t *field)
{
    return field[0] | field[1] << 8 | field[2] << 16 | (uint32_t)field[3] << 24;
}

/* Packet and shared RAM words are little endian on this controller.
 * Publish the low byte before reading the high byte from the packet. */
static inline __attribute__((always_inline)) void bt_copy16(uint16_t *field, const uint8_t *wire)
{
    uint8_t *bytes = (uint8_t *)field;
    bytes[0] = wire[0];
    bytes[1] = wire[1];
}

uint16_t bt_read16(const uint8_t *packet, unsigned offset);
uint32_t bt_read24(const uint8_t *packet, unsigned offset);
uint32_t bt_read32(const uint8_t *packet, unsigned offset);
/* The fixed-size peer address is copied inline by the ACL dispatcher.
 * Other users call the public routine with a run-time byte count. */
static inline __attribute__((always_inline)) void bt_reverse_copy(const uint8_t *source,
                                                                  uint8_t *target, int length)
{
    for (int i = 0; i < length; ++i)
        target[length - 1 - i] = source[i];
}

void bt_reverse(const uint8_t *source, uint8_t *target, int length);
void random_bytes(uint8_t *data, unsigned length);
char bt_hex_digit(int nibble);
extern char bt_address_text[18];
void bt_format_address(const uint8_t *address);

#endif
