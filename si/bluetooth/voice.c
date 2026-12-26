#include "bluetooth/voice.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_mask.h"
#include "bluetooth/slot_timer.h"
#include "system/fault.h"
#include <string.h>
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

enum { VOICE_ENABLE = 1u << 16, VOICE_ACTIVE = 1u << 5, VOICE_LEAD = 2 };
static const uint8_t sco_types[] = {5, 6, 7};

void radio_voice_disable(unsigned channel)
{
    BT_RADIO_CONTROL &= ~1u;
    if (channel == 0)
        BT_VOICE[0].control &= ~VOICE_ENABLE;
    else if (channel == 1)
        BT_VOICE[1].control &= ~VOICE_ENABLE;
}

void radio_voice_slots(unsigned mask)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i)
        classic_exchange.schedule[i] &= ~(3u << 13);
    if (mask)
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] |= mask << 13;
}

unsigned radio_voice_type(unsigned type)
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

unsigned radio_voice_delay(RadioLink *link)
{
    EscoParameters *parameters = &link->esco->parameters;
    uint32_t clock = radio_link_clock(link);
    if (parameters->timing & 2)
        clock ^= 1u << 26;
    int interval = parameters->interval;
    int distance = parameters->offset - (int)(clock % interval);
    if (distance < 0)
        distance += interval;
    if (distance <= VOICE_LEAD)
        distance += interval;
    return distance - VOICE_LEAD;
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
    link->esco->max_slots = 20;
    slot_timer_set(link->esco->timer, radio_voice_tick, link, delay);
}

static uint32_t dma_pair(const uint8_t *first, const uint8_t *second)
{
    uint32_t high = (uintptr_t)second - BT_EXCHANGE_BASE;
    uint32_t low = (uintptr_t)first - BT_EXCHANGE_BASE;
    return high << 16 | low;
}

void radio_voice_open(RadioLink *link, EscoParameters *parameters, uint8_t type)
{
    EscoLink *voice = bt_malloc(sizeof *voice);
    if (!voice) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    link->esco = voice;
    link->schedule_delay = 115;
    voice->receive.next = voice->receive.previous = &voice->receive;
    voice->transmit.next = voice->transmit.previous = &voice->transmit;
    baseband.last_sequence = 85;
    semaphore_create(&link->voice_ready, 0);
    voice->slot = 1;
    voice->timer = slot_timer_allocate();
    voice->retry_timer = slot_timer_allocate();
    voice->type = type;
    voice->discard = 120;
    memcpy(&voice->parameters, parameters, sizeof *parameters);

    unsigned transmit, receive;
    if (type) {
        transmit = radio_voice_type(parameters->tx_type);
        receive = radio_voice_type(parameters->rx_type);
    } else {
        parameters->lt_address = link->frame->mode & 7;
        receive = sco_types[parameters->rx_type];
        transmit = sco_types[parameters->tx_type];
    }
    VoicePort *port = &BT_VOICE[0];
    port->interval = parameters->rx_type > 13 ? 0x30 : 0;
    port->interval |= (parameters->lt_address & 7) | (type ? 0 : 8);
    port->format = (uint32_t)parameters->tx_length << 22 | parameters->rx_length << 12 |
                   transmit << 8 | receive << 4;
    port->control |= (uint32_t)parameters->interval << 24;
    link->frame->format |= VOICE_ACTIVE;

    /* The packet layout is given from the peer's point of view. */
    for (unsigned i = 0; i < 2; ++i)
        voice->rx[i] = receive_alloc(link->index, parameters->tx_length);
    for (unsigned i = 0; i < 2; ++i)
        voice->tx[i] = transmit_alloc(parameters->rx_length);
    for (unsigned i = 0; i < 2; ++i)
        memset(voice->tx[i]->data, 0xaa, parameters->rx_length);
    port->control = 0;
    port->rx = dma_pair(voice->rx[0]->data, voice->rx[1]->data);
    port->tx = dma_pair(voice->tx[0]->data, voice->tx[1]->data);
    port->control |= VOICE_ENABLE;
    slot_timer_set(voice->timer, radio_voice_anchor, link, VOICE_LEAD);
}

void radio_voice_close(RadioLink *link)
{
    EscoLink *voice = link->esco;
    if (!voice)
        return;

    radio_voice_disable(0);
    radio_voice_disable(1);
    if (voice->timer) {
        slot_timer_release(voice->timer);
        voice->timer = 0;
    }
    if (voice->retry_timer) {
        slot_timer_release(voice->retry_timer);
        voice->retry_timer = 0;
    }
    link->frame->format &= ~VOICE_ACTIVE;
    radio_voice_slots(3);
    radio_schedule_bit(15, false);
    radio_schedule_bit(11, false);
    interrupt_lock();
    radio_voice_buffers();
    receive_release(voice->rx[0]);
    receive_release(voice->rx[1]);
    for (unsigned i = 0; i < 3; ++i)
        if (voice->tx[i])
            transmit_release(voice->tx[i]);
    while (voice->transmit.next != &voice->transmit)
        transmit_release(transmit_front(&voice->transmit));
    while (voice->receive.next != &voice->receive) {
        ListHead *first = voice->receive.next;
        list_join(first->next, first->previous);
        receive_release((ReceivePacket *)first);
    }
    if (voice->sync)
        bt_free(voice->sync);
    bt_free(voice);
    link->esco = NULL;
    interrupt_unlock();
    semaphore_post(&link->voice_ready);
}
