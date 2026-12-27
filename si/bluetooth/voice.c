#include "bluetooth/voice.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/voice_dma.h"
#include "system/fault.h"
#include <string.h>

/* Standard mSBC silence, with the two-byte H2 header supplied separately.
 * Each group of four blocks occupies 104 bits. */
#define SILENT_GROUP 0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6d, 0xdd, 0xb6, 0xdb
const uint8_t msbc_silence[] = {
    0xad, 0,    0,    0xc5, 0,    0,    0,    0,    SILENT_GROUP, SILENT_GROUP, SILENT_GROUP,
    0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb,         0x6c,         0};
#undef SILENT_GROUP
const uint16_t h2_sequence[] = {0, 3, 12, 15};
_Static_assert(sizeof msbc_silence + 2 == 2 * VOICE_HALF, "Wideband voice payload");

static const uint8_t sco_types[] = {5, 6, 7};

CLASSIC_RF_CODE uint8_t radio_voice_type(uint8_t type)
{
    switch (type) {
        case 0:
        case 7:
        case 12:
        case 13:
            return type;
        case 38:
            return 6;
        case 55:
            return 7;
        case 44:
            return 12;
        case 61:
            return 13;
        default:
            return 0;
    }
}

CLASSIC_RF_CODE void radio_voice_open(RadioLink *link, EscoParameters *parameters, unsigned type)
{
    EscoLink *voice = bt_malloc(sizeof *voice);
    if (!voice) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    link->esco = voice;
    link->schedule_delay = 115;
    voice->receive.previous = voice->receive.next = &voice->receive;
    voice->transmit.previous = voice->transmit.next = &voice->transmit;
    baseband.last_sequence = 85;
    semaphore_create(&link->voice_ready, 0);
    voice->slot = 1;
    voice->timer = slot_timer_allocate();
    voice->retry_timer = slot_timer_allocate();
    voice->type = type;
    voice->discard = 120;
    memcpy(&voice->parameters, parameters, sizeof *parameters);

    uint8_t transmit, receive;
    uint8_t rx_type = parameters->rx_type;
    bool enhanced = rx_type > 13;
    if (type) {
        transmit = radio_voice_type(parameters->tx_type);
        receive = radio_voice_type(rx_type);
    } else {
        parameters->lt_address = link->frame->mode & 7;
        receive = sco_types[rx_type];
        transmit = sco_types[parameters->tx_type];
    }
    uint8_t address = parameters->lt_address;
    VoicePort *port = &BT_VOICE[0];
    port->interval = (enhanced << 4) | (enhanced << 5);
    port->interval |= (address & 7) | ((type == 0) << 3);
    port->format = (uint32_t)parameters->tx_length << 22 | transmit << 8 | receive << 4 |
                   parameters->rx_length << 12;
    port->control |= (uint32_t)parameters->interval << 24;
    link->frame->format |= VOICE_ACTIVE;

    /* The packet layout is given from the peer's point of view. */
    voice->rx[0] = receive_alloc(link->index, parameters->tx_length);
    voice->rx[1] = receive_alloc(link->index, parameters->tx_length);
    voice->tx[0] = transmit_alloc(parameters->rx_length);
    voice->tx[1] = transmit_alloc(parameters->rx_length);
    memset(voice->tx[0]->data, 0xaa, parameters->rx_length);
    memset(voice->tx[1]->data, 0xaa, parameters->rx_length);
    port->control = 0;
    WRITE_VOICE_DMA(port->rx, voice->rx[0]->data, voice->rx[1]->data);
    WRITE_VOICE_DMA(port->tx, voice->tx[0]->data, voice->tx[1]->data);
    port->control |= VOICE_ENABLE;
    slot_timer_set(voice->timer, radio_voice_anchor, link, VOICE_LEAD);
}

void radio_voice_anchor(void *context)
{
    RadioLink *link = context;
    if (!link->esco) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    unsigned delay = radio_voice_delay(link);
    /* Request single-slot ACL traffic on the first received packet. */
    link->esco->slot_request_age = VOICE_SLOT_REQUEST_PERIOD - 1;
    slot_timer_set(link->esco->timer, radio_voice_tick, link, delay);
}
