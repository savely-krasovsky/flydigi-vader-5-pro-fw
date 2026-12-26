#ifndef SI_BLUETOOTH_BYTES_H
#define SI_BLUETOOTH_BYTES_H

#include <stdint.h>

/* The controller SDK calls this entry point by name. */
void endian_change(uint8_t *data, uint16_t length);

uint16_t bt_read16(const uint8_t *packet, unsigned offset);
uint32_t bt_join24(uint8_t low, uint8_t middle, uint8_t high);
uint32_t bt_read32(const uint8_t *packet, unsigned offset);
void bt_reverse(const uint8_t *source, uint8_t *target, int length);
char bt_hex_digit(int nibble);
extern char bt_address_text[18];
void bt_format_address(const uint8_t *address);

#endif
