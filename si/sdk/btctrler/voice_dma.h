#ifndef SI_VOICE_DMA_H
#define SI_VOICE_DMA_H

#include "driver/br23.h"
#include <stdbool.h>

/* VoicePort.control */
enum { VOICE_BANK = 1 << 0, VOICE_ENABLE = 1 << 16, VOICE_INTERVAL_SHIFT = 24 };

/* VoicePort.timing: set when the packet was missed. */
enum { VOICE_TIMING_ERROR = 1 << 12 };

/* VoicePort.interval: the logical transport address in the low three bits. The
 * enhanced rate sets both rate bits. */
enum { VOICE_SCO = 1 << 3, VOICE_RATE_SHIFT = 4 };

/* VoicePort.format: two lengths, two packet types and the sequence number. */
enum {
    VOICE_SEQUENCE = 1 << 3,
    VOICE_RX_TYPE_SHIFT = 4,
    VOICE_TX_TYPE_SHIFT = 8,
    VOICE_RX_LENGTH_SHIFT = 12,
    VOICE_TX_LENGTH_SHIFT = 22,
};

/* Sample the live exchange base for the high bank before the low bank. */
#define WRITE_VOICE_DMA(port, first, second)                                                       \
    do {                                                                                           \
        uint32_t high = (uintptr_t)(second) - BT_EXCHANGE_BASE;                                    \
        uint32_t low = (uintptr_t)(first) - BT_EXCHANGE_BASE;                                      \
        (port) = high << 16 | low;                                                                 \
    } while (0)

#endif
