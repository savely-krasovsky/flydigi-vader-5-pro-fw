#ifndef SI_RADIO_TRIM_H
#define SI_RADIO_TRIM_H

#include <stddef.h>
#include <stdint.h>

/* Record 93 holds byte-packed I/Q offsets and compensation terms.
 * The driver reads them bytewise even from the in-memory copy. */
typedef struct {
    uint16_t crc;
    int16_t tx_i, tx_q, tx_pu1, tx_pu2, tx_ps3;
    int16_t rx_i, rx_q, rx_pu2, rx_ps3;
} __attribute__((packed)) RadioTrim;

_Static_assert(sizeof(RadioTrim) == 20 && offsetof(RadioTrim, tx_i) == 2 &&
                   offsetof(RadioTrim, rx_i) == 12,
               "Analog trim record");

extern RadioTrim radio_trim;
void radio_apply_trim(void);

#endif
