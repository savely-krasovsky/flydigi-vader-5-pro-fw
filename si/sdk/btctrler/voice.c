#include "sdk/btctrler/voice.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/voice_dma.h"
#include "sdk/btctrler/voice_packet.h"
#include "sdk/btctrler/voice_port.h"
#include "kernel/assert.h"
#include <string.h>

/* A new link leaves the radio to its peers for SETTLE_PACKETS packets and drops
 * the first DISCARD_PACKETS that it receives. */
enum { SETTLE_PACKETS = 115, DISCARD_PACKETS = 120 };

static const uint8_t sco_types[] = {PACKET_HV1, PACKET_HV2, PACKET_HV3};

uint8_t radio_voice_type(uint8_t type)
{
    switch (type) {
        case ESCO_POLL:
        case ESCO_EV3:
        case ESCO_EV4:
        case ESCO_EV5:
            return type;
        case ESCO_2_EV3:
            return PACKET_2_EV3;
        case ESCO_3_EV3:
            return PACKET_3_EV3;
        case ESCO_2_EV5:
            return PACKET_2_EV5;
        case ESCO_3_EV5:
            return PACKET_3_EV5;
        default:
            return PACKET_NULL;
    }
}

void radio_voice_open(RadioLink *link, EscoParameters *parameters, unsigned type)
{
    EscoLink *voice = bt_malloc(sizeof *voice);
    BR23_ASSERT(voice);
    link->esco = voice;
    link->schedule_delay = SETTLE_PACKETS;
    voice->receive.previous = voice->receive.next = &voice->receive;
    voice->transmit.previous = voice->transmit.next = &voice->transmit;
    baseband.last_sequence = VOICE_NO_SEQUENCE;
    semaphore_create(&link->voice_ready, 0);
    voice->slot = 1;
    voice->timer = slot_timer_allocate();
    voice->retry_timer = slot_timer_allocate();
    voice->type = type;
    voice->discard = DISCARD_PACKETS;
    memcpy(&voice->parameters, parameters, sizeof *parameters);

    uint8_t transmit, receive;
    uint8_t rx_type = parameters->rx_type;
    bool enhanced = rx_type > ESCO_EV5;
    if (type != LINK_TYPE_SCO) {
        transmit = radio_voice_type(parameters->tx_type);
        receive = radio_voice_type(rx_type);
    } else {
        parameters->lt_address = link->frame->mode & FRAME_LT_ADDRESS;
        transmit = sco_types[parameters->tx_type];
        receive = sco_types[rx_type];
    }
    VoicePort *port = &BT_VOICE[0];
    voice_set_interval(port, enhanced, type == LINK_TYPE_SCO, parameters->lt_address);
    voice_set_format(port, transmit, parameters->tx_length, receive, parameters->rx_length);
    port->control |= (uint32_t)parameters->interval << VOICE_INTERVAL_SHIFT;
    link->frame->format |= FRAME_VOICE;

    /* The packet layout is given from the peer's point of view. */
    voice->rx[0] = receive_alloc(link->index, parameters->tx_length);
    voice->rx[1] = receive_alloc(link->index, parameters->tx_length);
    voice->tx[0] = transmit_alloc(parameters->rx_length);
    voice->tx[1] = transmit_alloc(parameters->rx_length);
    memset(voice->tx[0]->data, CVSD_SILENCE, parameters->rx_length);
    memset(voice->tx[1]->data, CVSD_SILENCE, parameters->rx_length);
    port->control = 0;
    WRITE_VOICE_DMA(port->rx, voice->rx[0]->data, voice->rx[1]->data);
    WRITE_VOICE_DMA(port->tx, voice->tx[0]->data, voice->tx[1]->data);
    port->control |= VOICE_ENABLE;

    slot_timer_set(voice->timer, radio_voice_anchor, link, VOICE_LEAD);
}

void radio_voice_anchor(void *context)
{
    RadioLink *link = context;
    BR23_ASSERT(link->esco);
    unsigned delay = radio_voice_delay(link);
    /* Request single-slot ACL traffic on the first received packet. */
    link->esco->slot_request_age = VOICE_SLOT_REQUEST_PERIOD - 1;
    slot_timer_set(link->esco->timer, radio_voice_tick, link, delay);
}

/* Standard mSBC silence, with the two-byte H2 header supplied separately.
 * Each group of four blocks occupies 104 bits. */
#define SILENT_GROUP 0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6d, 0xdd, 0xb6, 0xdb
const uint8_t msbc_silence[] = {
    0xad, 0,    0,    0xc5, 0,    0,    0,    0,    SILENT_GROUP, SILENT_GROUP, SILENT_GROUP,
    0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb,         0x6c,         0};
#undef SILENT_GROUP
const uint16_t h2_sequence[] = {0, 3, 12, 15};
_Static_assert(sizeof msbc_silence + 2 == 2 * VOICE_HALF, "Wideband voice payload");
