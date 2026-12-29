#ifndef SI_SWITCH_MCU_H
#define SI_SWITCH_MCU_H

#include <stdint.h>
#include <stddef.h>

enum {
    MCU_DATA_SIZE = 312,
    NFC_PAGE_SIZE = 4,
    NFC_FIRST_PART = 245,
    NFC_TAG_SIZE = 135 * NFC_PAGE_SIZE,
    NFC_INITIALIZE = 0,
    NFC_POLL = 1,
    NFC_IDLE = 2,
    NFC_FINISH_WRITE = 4,
    NFC_READ = 6,
    NFC_WRITE = 8,
    NFC_WRITE_ACTIVE = 1u << 4,
    NFC_WRITE_COMPLETE = 1u << 5
};

typedef struct {
    uint8_t command, poll_count, request_ticks, request, status_count, write_delay;
    uint8_t block, phase;
    uint8_t write_page, write_size, write_section, write_offset;
} NfcTransfer;

typedef struct {
    uint8_t first, last;
} NfcPageRange;

/* The first data packet carries a page list before the tag bytes.
 * A continuation uses the full payload area for data. */
typedef struct {
    uint8_t prefix[8], uid[7], metadata[4], signature[32];
    uint8_t range_count;
    NfcPageRange primary, extra[3];
    uint8_t data[NFC_FIRST_PART];
} NfcReadPayload;

typedef struct {
    uint8_t type, reserved, command, sequence, block;
    uint8_t size_high, size_low;
    union {
        uint8_t payload[MCU_DATA_SIZE - 7];
        NfcReadPayload read;
    };
} McuResponse;

_Static_assert(sizeof(NfcTransfer) == 12 && sizeof(McuResponse) == MCU_DATA_SIZE, "Switch NFC");

_Static_assert(offsetof(McuResponse, read.metadata) == 22 &&
                   offsetof(McuResponse, read.signature) == 26 &&
                   offsetof(McuResponse, read.range_count) == 58 &&
                   offsetof(McuResponse, read.data) == 67,
               "Switch NFC tag fragment");

/* SwitchSession.mcu_mode, and the state that the MCU reports. */
enum { MCU_MODE_STANDBY = 1, MCU_MODE_NFC = 4 };

typedef struct SwitchSession SwitchSession;

void switch_mcu_response(SwitchSession *session);
void switch_end_write(void);

#endif
