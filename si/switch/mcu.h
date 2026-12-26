#ifndef SI_SWITCH_MCU_H
#define SI_SWITCH_MCU_H

#include <stdint.h>

enum {
    MCU_DATA_SIZE = 312,
    NFC_PAGE_SIZE = 4,
    NFC_TAG_SIZE = 135 * NFC_PAGE_SIZE,
    NFC_INITIALIZE = 0,
    NFC_POLL = 1,
    NFC_IDLE = 2,
    NFC_READ = 6,
    NFC_WRITE = 8,
    NFC_WRITE_ACTIVE = 1u << 4,
    NFC_WRITE_COMPLETE = 1u << 5
};

typedef struct {
    uint8_t command, poll_count, before_request, request, status_count, write_delay;
    uint8_t block, phase;
    uint8_t write_page, write_size, write_section, write_offset;
} NfcTransfer;

typedef struct {
    uint8_t type, reserved, command, sequence, block;
    uint8_t size_high, size_low;
    uint8_t payload[MCU_DATA_SIZE - 7];
} McuResponse;

_Static_assert(sizeof(NfcTransfer) == 12 && sizeof(McuResponse) == MCU_DATA_SIZE, "Switch NFC");

void switch_mcu_response(void);

#endif
