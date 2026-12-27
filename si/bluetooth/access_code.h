#ifndef SI_ACCESS_CODE_H
#define SI_ACCESS_CODE_H

#include "bluetooth/baseband.h"

void radio_access_parity(uint8_t parity[5], const uint8_t address[6]);
void radio_fhs(const uint8_t address[6], uint32_t device_class, uint8_t lt_address,
               uint8_t packet[18]);
void radio_set_address(RadioFrame *frame, const uint8_t address[6]);
void radio_set_parity(RadioFrame *frame, const uint8_t parity[5]);
/* The format occupies the low five bits and the train selector bit 7.
 * Keep the two intervening control bits in a single descriptor update. */
static inline void radio_write_format(RadioFrame *frame, uint8_t value)
{
    frame->format = (frame->format & 0x60) | value;
}

void radio_set_format(RadioFrame *frame, uint8_t train, uint8_t format);
void radio_set_offset(RadioFrame *frame, int32_t offset);
void radio_tx_pointer(RadioFrame *frame, unsigned bank, const void *buffer);

#endif
