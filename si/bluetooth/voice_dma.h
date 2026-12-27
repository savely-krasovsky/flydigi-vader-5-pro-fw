#ifndef SI_VOICE_DMA_H
#define SI_VOICE_DMA_H

#include "driver/br23.h"
#include <stdbool.h>

enum { VOICE_ENABLE = 1u << 16, VOICE_ACTIVE = 1u << 5 };

/* BR23 groups eSCO negotiation and the port setup helpers in the
 * Classic RF section, separate from the slot timer callbacks. */
#define VOICE_SETUP_CODE __attribute__((section(".text.classic_rf_code.voice_setup")))

void voice_set_interval(VoicePort *port, bool enhanced, bool sco, uint8_t address);
void voice_set_format(VoicePort *port, uint8_t transmit, uint16_t tx_length, uint8_t receive,
                      uint16_t rx_length);

/* Sample the live exchange base for the high bank before the low bank. */
#define WRITE_VOICE_DMA(port, first, second)                                                       \
    do {                                                                                           \
        uint32_t high = (uintptr_t)(second) - BT_EXCHANGE_BASE;                                    \
        uint32_t low = (uintptr_t)(first) - BT_EXCHANGE_BASE;                                      \
        (port) = high << 16 | low;                                                                 \
    } while (0)

#endif
