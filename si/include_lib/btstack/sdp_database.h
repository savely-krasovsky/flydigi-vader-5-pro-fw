#ifndef SI_BLUETOOTH_SDP_DATABASE_H
#define SI_BLUETOOTH_SDP_DATABASE_H

#include <stdint.h>

/* The outer sequence encloses the HID and Device ID records, each of
 * which includes its own three-byte sequence header. */
enum { SDP_SEQUENCE_HEADER = 3 };

typedef struct {
    const uint8_t *records;
    uint16_t hid_size, pnp_size;
} SdpRecords;

/* Return NULL if the current mode has no SDP records. */
const SdpRecords *sdp_database(void);

#endif
