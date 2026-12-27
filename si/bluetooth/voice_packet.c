#include "bluetooth/voice.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/voice_dma.h"
#include "system/fault.h"
#include <string.h>

enum { VOICE_DATA = 4, CVSD = 2, BAD_FRAME = 0x20 };

/* Reset copies both counters from flash after clearing BSS. The sequence
 * starts at zero but shares the startup data block with the bank sentinel. */
static uint8_t msbc_sequence __attribute__((section(".data.voice_state"))) = 0;
static uint8_t previous_voice_bank __attribute__((section(".data.voice_state"))) = 0x55;

/* The SDK keeps the synchronous clock, buffer and packet routines together
 * in the Classic RF section. */
#pragma code_seg(".text.classic_rf_code.voice_packet")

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
        return distance + (interval - VOICE_LEAD);
    return distance - VOICE_LEAD;
}

unsigned radio_voice_space(unsigned index, unsigned size)
{
    return receive_available((uint8_t)index, size);
}

static void idle_packet(EscoLink *voice, unsigned bank, uint16_t *h2_header)
{
    if (voice->parameters.air_mode == CVSD) {
        memset(voice->tx[bank]->data, 0xaa, voice->parameters.rx_length);
        return;
    }
    *h2_header = 0x801 | (h2_sequence[msbc_sequence] << 12);
    if (++msbc_sequence >= 4)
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
        /* The allocation failure path walks the pending queue under
         * the interrupt lock before rechecking the DMA bank. */
        ListHead *queue = &voice->receive;
        for (ListHead *item = queue->next; item != queue; item = item->next) {
        }
        interrupt_unlock();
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
    radio_voice_schedule(0, true, true);
}

void radio_voice_tick(void *context)
{
    uint16_t h2_header = 0;
    RadioLink *link = context;
    /* Unlike a retry, the packet callback keeps its initial DMA owner
     * even if another link takes over while the clock is being sampled. */
    EscoLink *voice = link->esco;
    VoicePort *port = &BT_VOICE[0];
    unsigned bank = port->control & 1;
    ReceivePacket *packet = voice->rx[bank];
    if (radio_multiple_links()) {
        if (link->schedule_delay) {
            if (--link->schedule_delay == 8) {
                activity_run_others(&link->activity, voice->parameters.interval * 4);
                controller_post_link(link, 2, LINK_LIMIT_PEERS, 1);
            }
            int delay = radio_voice_delay(link);
            if (delay <= 1)
                delay += voice->parameters.interval;
            slot_timer_set(voice->timer, radio_voice_tick, link, delay);
            return;
        }
        activity_run_for(&link->activity, voice->parameters.interval * 3);
    }
    int delay = radio_voice_delay(link);
    if (delay <= 1)
        delay += voice->parameters.interval;
    unsigned retry = 2 * voice->slot;
    slot_timer_set(voice->timer, radio_voice_tick, link, delay);
    retry = delay == 13 || delay == 11 ? 3 : retry;
    slot_timer_set(voice->retry_timer, radio_voice_retry, link, retry);
    rotate(link, voice, bank, &h2_header);

    packet->llid = VOICE_DATA;
    packet->length = port->format >> 22;
    packet->hci[0] = 0;
    packet->hci[1] = 0;
    packet->hci[2] = 0;
    packet->hci[3] = packet->length;
    packet->clock = radio_link_clock(link);
    if (packet->length != voice->parameters.rx_length) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    bool timing_error = port->timing & 0x1000;
    bool sco = port->interval & 8;
    uint8_t last = previous_voice_bank;
    previous_voice_bank = bank;
    bool valid = bank != last;
    valid &= sco || !timing_error;
    if (valid)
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

#pragma code_seg()
