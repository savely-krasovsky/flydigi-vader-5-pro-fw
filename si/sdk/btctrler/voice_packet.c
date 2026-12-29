#include "sdk/btctrler/voice_packet.h"
#include "sdk/btctrler/audio_queue.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/voice.h"
#include "sdk/btctrler/voice_dma.h"
#include "sdk/btctrler/voice_port.h"
#include "sdk/btctrler/voice_schedule.h"
#include "kernel/fault.h"
#include <string.h>

/* ReceivePacket.llid of a synchronous packet, and its status in the HCI header. */
enum { VOICE_DATA = 4, BAD_FRAME = 0x20 };

/* The H2 header: a synchronization word whose top four bits carry the sequence. */
enum { H2_SYNC = 0x801, H2_SEQUENCE_SHIFT = 12 };

/* The peers are limited this many packets before the voice link takes its slots. */
enum { LIMIT_PEERS_PACKETS = 8 };

/* previous_voice_bank before the first packet. */
enum { NO_BANK = 0x55 };

static uint8_t msbc_sequence;
static uint8_t previous_voice_bank = NO_BANK;

unsigned radio_voice_delay(RadioLink *link)
{
    EscoParameters *parameters = &link->esco->parameters;
    uint32_t clock = classic_anchor_clock(radio_link_clock(link), parameters->timing);
    int interval = parameters->interval;
    int distance = parameters->offset - (int)(clock % interval);
    if (distance < 0)
        distance += interval;
    if (distance <= VOICE_LEAD)
        return distance + (interval - VOICE_LEAD);
    return distance - VOICE_LEAD;
}

unsigned radio_voice_space(unsigned index, unsigned size)
{
    return receive_available((uint8_t)index, size);
}

static void idle_packet(EscoLink *voice, unsigned bank, uint16_t *h2_header)
{
    if (voice->parameters.air_mode == AIR_MODE_CVSD) {
        memset(voice->tx[bank]->data, CVSD_SILENCE, voice->parameters.rx_length);
        return;
    }
    *h2_header = H2_SYNC | (h2_sequence[msbc_sequence] << H2_SEQUENCE_SHIFT);
    if (++msbc_sequence >= sizeof h2_sequence / sizeof h2_sequence[0])
        msbc_sequence = 0;
    switch (voice->parameters.rx_length) {
        case 2 * VOICE_HALF:
            memcpy(voice->tx[bank]->data, h2_header, sizeof *h2_header);
            memcpy(voice->tx[bank]->data + 2, msbc_silence, voice->parameters.rx_length - 2);
            break;
        case VOICE_HALF:
            memcpy(voice->tx[0]->data, h2_header, sizeof *h2_header);
            memcpy(voice->tx[0]->data + 2, msbc_silence, voice->parameters.rx_length - 2);
            memcpy(voice->tx[1]->data, msbc_silence + VOICE_HALF - 2, voice->parameters.rx_length);
            break;
        default:
            break;
    }
}

static void rotate(RadioLink *link, EscoLink *voice, unsigned bank, uint16_t *h2_header)
{
    /* The capacity and trim operations can run with interrupts enabled. */
    unsigned size = voice->parameters.tx_length;
    if (radio_voice_space(link->index, size) < voice->parameters.tx_length * 4u)
        radio_voice_trim();
    voice->rx[bank] = receive_alloc(link->index, voice->parameters.tx_length);
    voice->pending_yields++;
    if (!voice->rx[bank]) {
        interrupt_lock();
        interrupt_unlock();
        /* The bank is read again after the lock. */
        if (!voice->rx[bank]) {
            cpu_assert_debug();
            for (;;) {
            }
        }
    }
    WRITE_VOICE_DMA(BT_VOICE[0].rx, voice->rx[0]->data, voice->rx[1]->data);
    TransmitPacket *next = transmit_front(&voice->transmit);
    if (next) {
        transmit_release(voice->tx[bank]);
        voice->tx[bank] = next;
        radio_queue_detach(&next->queue);
    } else {
        idle_packet(voice, bank, h2_header);
    }
    WRITE_VOICE_DMA(BT_VOICE[0].tx, voice->tx[0]->data, voice->tx[1]->data);
    radio_voice_schedule(VOICE_SLOTS_WINDOW, true, true);
}

/* The slots until the next anchor, or the one after it if that is too close. */
static int next_anchor(RadioLink *link, const EscoLink *voice)
{
    int delay = (int)radio_voice_delay(link);
    if (delay <= 1)
        delay += voice->parameters.interval;
    return delay;
}

/* The other links keep the radio until the new voice link has settled. */
static void settle(RadioLink *link, EscoLink *voice)
{
    if (--link->schedule_delay == LIMIT_PEERS_PACKETS) {
        activity_run_others(&link->activity, voice->parameters.interval * 4);
        controller_post_link(link, 2, LINK_LIMIT_PEERS, 1);
    }
    slot_timer_set(voice->timer, radio_voice_tick, link, next_anchor(link, voice));
}

/* A packet is good if the hardware moved to the other bank for it. Only an
 * eSCO link has a valid timing flag. */
static bool packet_valid(const VoicePort *port, uint8_t bank)
{
    bool timing_error = port->timing & VOICE_TIMING_ERROR;
    bool sco = port->interval & VOICE_SCO;
    uint8_t last = previous_voice_bank;
    previous_voice_bank = bank;
    bool valid = bank != last;
    valid &= sco || !timing_error;
    return valid;
}

static void fill_header(RadioLink *link, const VoicePort *port, ReceivePacket *packet)
{
    packet->llid = VOICE_DATA;
    packet->length = port->format >> VOICE_TX_LENGTH_SHIFT;
    packet->hci[0] = 0;
    packet->hci[1] = 0;
    packet->hci[2] = 0;
    packet->hci[3] = packet->length;
    packet->clock = radio_link_clock(link);
}

void radio_voice_tick(void *context)
{
    uint16_t h2_header = 0;
    RadioLink *link = context;
    /* Unlike a retry, the packet callback keeps its initial DMA owner
     * even if another link takes over while the clock is being sampled. */
    EscoLink *voice = link->esco;
    VoicePort *port = &BT_VOICE[0];
    unsigned bank = port->control & VOICE_BANK;
    ReceivePacket *packet = voice->rx[bank];
    if (radio_multiple_links()) {
        if (link->schedule_delay) {
            settle(link, voice);
            return;
        }
        activity_run_for(&link->activity, voice->parameters.interval * 3);
    }
    int delay = next_anchor(link, voice);
    unsigned retry = 2 * voice->slot;
    slot_timer_set(voice->timer, radio_voice_tick, link, delay);
    retry = delay == 13 || delay == 11 ? 3 : retry;
    slot_timer_set(voice->retry_timer, radio_voice_retry, link, retry);
    rotate(link, voice, bank, &h2_header);

    fill_header(link, port, packet);
    if (packet->length != voice->parameters.rx_length) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    if (packet_valid(port, bank))
        voice->rx_count++;
    else
        packet->hci[2] |= BAD_FRAME;
    voice->retry_state = voice->parameters.window < 2 ? VOICE_RETRY_END : VOICE_RETRY_START;
    voice->slot_request_age++;
    if (voice->remove_pending || link->packet_offset) {
        receive_release(packet);
    } else if (voice->discard) {
        --voice->discard;
        receive_release(packet);
    } else {
        voice->discard = 0;
        receive_enqueue(&voice->receive, packet);
    }
    semaphore_post(&link->voice_ready);
}
