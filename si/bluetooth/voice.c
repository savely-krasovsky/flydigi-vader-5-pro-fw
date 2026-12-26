#include "bluetooth/voice.h"
#include "bluetooth/exchange.h"
#include "driver/br23.h"

static uint32_t voice_banks(void)
{
    /* Both banks initially point to the same idle audio buffer. Each
     * descriptor is relative to the hardware exchange base. */
    uintptr_t buffer = (uintptr_t)classic_exchange.voice;
    unsigned high = buffer - BT_EXCHANGE_BASE;
    unsigned low = buffer - BT_EXCHANGE_BASE;
    return (high << 16) | low;
}

void radio_voice_buffers(void)
{
    BT_VOICE[0].format = 0x14050770;
    BT_VOICE[1].format = 0x14050770;
    BT_VOICE[1].rx = voice_banks();
    BT_VOICE[1].tx = voice_banks();
    BT_VOICE[0].rx = voice_banks();
    BT_VOICE[0].tx = voice_banks();
}
