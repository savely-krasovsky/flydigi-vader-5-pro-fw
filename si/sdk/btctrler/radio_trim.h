#ifndef SI_RADIO_TRIM_H
#define SI_RADIO_TRIM_H

#include <stddef.h>
#include <stdint.h>

/* The trim record holds byte-packed I/Q offsets and compensation terms.
 * The driver reads them bytewise even from the in-memory copy. */
typedef struct {
    uint16_t crc;
    int16_t tx_i, tx_q, tx_pu1, tx_pu2, tx_ps3;
    int16_t rx_i, rx_q, rx_pu2, rx_ps3;
} __attribute__((packed)) RadioTrim;

_Static_assert(sizeof(RadioTrim) == 20 && offsetof(RadioTrim, tx_i) == 2 &&
                   offsetof(RadioTrim, rx_i) == 12,
               "Analog trim record");

/* Where the terms go. BtModem.tx_dc has two signed values of ten bits, the two I/Q
 * registers have bytes, and the RX offset is in the analog part. */
enum { TX_DC_MASK = 0x3ff, TX_DC_Q_SHIFT = 10 };
enum { IQ_MASK = 0xff, TX_IQ_PU2_SHIFT = 8, TX_IQ_PS3_SHIFT = 16, RX_IQ_PS3_SHIFT = 8 };

extern RadioTrim radio_trim;
void radio_apply_trim(void);

#endif
