#ifndef SI_RADIO_FRAME_H
#define SI_RADIO_FRAME_H

#include "sdk/btctrler/baseband.h"
#include <stdbool.h>
#include <stdint.h>

/* Above the last level, so that the limit of the board applies. */
enum { RADIO_FULL_POWER = 15 };

enum { RADIO_MAX_GAIN = 15 };

/* The longest ACL payload, that of a 3-DH5 packet. */
enum { MAX_ACL_BYTES = 1021 };

enum PowerResult { POWER_SET, POWER_AT_MINIMUM, POWER_AT_MAXIMUM };
unsigned radio_set_power(RadioLink *link, bool relative, int8_t level);
void radio_tx_prepare(RadioFrame *frame, unsigned slot, const void *payload, unsigned length,
                      unsigned llid, unsigned type);

void radio_gain(RadioFrame *frame, bool automatic, int gain);
void radio_frame_power(RadioFrame *frame, unsigned level);
void radio_frame_calibrate(RadioFrame *frame);
void radio_frame_edr(RadioFrame *frame, uint8_t enable);
void radio_frame_key(RadioFrame *frame, const uint8_t *key);
void radio_frame_encryption(RadioFrame *frame, uint8_t rx, uint8_t tx);
int radio_multiple_links(void);
RadioFrame *radio_frame_alloc(void);

uint32_t radio_tx_power(unsigned level);
uint32_t radio_tx_settings(unsigned level);

extern const int8_t gain_offset[33];

enum LinkPowerAdjustment radio_frame_agc(const RadioFrame *frame);

#endif
