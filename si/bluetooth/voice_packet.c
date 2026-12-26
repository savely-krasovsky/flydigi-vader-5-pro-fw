#include "bluetooth/voice.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/voice_dma.h"
#include "system/fault.h"
#include <string.h>

enum { VOICE_DATA = 4, CVSD = 2, BAD_FRAME = 0x20, VOICE_HALF = 30 };

VoiceState voice_state = {.bank = 0x55};

/* Standard mSBC silence, with the two-byte H2 header supplied separately.
 * Each group of four blocks occupies 104 bits. */
#define SILENT_GROUP 0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb, 0x6d, 0xdd, 0xb6, 0xdb
static const uint8_t msbc_silence[] = {
    0xad, 0,    0,    0xc5, 0,    0,    0,    0,    SILENT_GROUP, SILENT_GROUP, SILENT_GROUP,
    0x77, 0x6d, 0xb6, 0xdd, 0xdb, 0x6d, 0xb7, 0x76, 0xdb,         0x6c,         0};
#undef SILENT_GROUP
static const uint16_t h2_sequence[] = {0, 3, 12, 15};
_Static_assert(sizeof msbc_silence + 2 == 2 * VOICE_HALF, "Wideband voice payload");

unsigned radio_voice_space(unsigned index, unsigned size)
{
    return receive_available((uint8_t)index, size);
}

/* The budget and queued count are shared across both radio links. */
void radio_voice_trim(void)
{
    unsigned queued = 0, dropped = 0;
    uint8_t limit = 2;
    for (unsigned i = 0; i < BR_EDR_LINKS; i++) {
        if (!connections[i].esco)
            continue;
        interrupt_lock();
        ListHead *queue = &connections[i].link->esco->receive;
        for (ListHead *item = queue->next; item != queue; item = item->next)
            queued++;
        if (queued == 1)
            limit = 1;
        while (dropped < limit && queue->next != queue) {
            ListHead *item = queue->next;
            list_join(item->next, item->previous);
            receive_release((ReceivePacket *)item);
            dropped++;
        }
        interrupt_unlock();
    }
}

static void idle_packet(EscoLink *voice, unsigned bank)
{
    unsigned length = voice->parameters.rx_length;
    if (voice->parameters.air_mode == CVSD) {
        memset(voice->tx[bank]->data, 0xaa, length);
        return;
    }
    uint16_t header = 0x801 | (h2_sequence[voice_state.sequence] << 12);
    if (++voice_state.sequence >= 4)
        voice_state.sequence = 0;
    if (length == VOICE_HALF) {
        memcpy(voice->tx[0]->data, &header, sizeof header);
        memcpy(voice->tx[0]->data + 2, msbc_silence, length - 2);
        memcpy(voice->tx[1]->data, msbc_silence + VOICE_HALF - 2, length);
    } else if (length == 2 * VOICE_HALF) {
        memcpy(voice->tx[bank]->data, &header, sizeof header);
        memcpy(voice->tx[bank]->data + 2, msbc_silence, length - 2);
    }
}

static void rotate(RadioLink *link, unsigned bank)
{
    EscoLink *voice = link->esco;
    unsigned size = voice->parameters.tx_length;
    if (radio_voice_space(link->index, size) < size * 4)
        radio_voice_trim();
    voice->rx[bank] = receive_alloc(link->index, size);
    voice->adjust_window++;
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
    BT_VOICE[0].rx = voice_dma_pair(voice->rx[0]->data, voice->rx[1]->data);
    TransmitPacket *next = transmit_front(&voice->transmit);
    if (next) {
        transmit_release(voice->tx[bank]);
        voice->tx[bank] = next;
        radio_queue_detach(&next->queue);
    } else {
        idle_packet(voice, bank);
    }
    BT_VOICE[0].tx = voice_dma_pair(voice->tx[0]->data, voice->tx[1]->data);
    radio_voice_schedule(0, true, true);
}

static unsigned next_tick(RadioLink *link)
{
    int delay = radio_voice_delay(link);
    if (delay <= 1)
        delay += link->esco->parameters.interval;
    slot_timer_set(link->esco->timer, radio_voice_tick, link, delay);
    return delay;
}

void radio_voice_tick(void *context)
{
    RadioLink *link = context;
    EscoLink *voice = link->esco;
    VoicePort *port = &BT_VOICE[0];
    unsigned bank = port->control & 1;
    ReceivePacket *packet = voice->rx[bank];
    if (radio_multiple_links()) {
        if (link->schedule_delay) {
            if (--link->schedule_delay == 8) {
                activity_run_others(&link->activity, voice->parameters.interval * 4);
                controller_post_link(link, 2, 7, 1);
            }
            next_tick(link);
            return;
        }
        activity_run_for(&link->activity, voice->parameters.interval * 3);
    }
    unsigned delay = next_tick(link);
    unsigned retry = delay == 11 || delay == 13 ? 3 : 2 * voice->slot;
    slot_timer_set(voice->retry_timer, radio_voice_retry, link, retry);
    rotate(link, bank);

    packet->llid = VOICE_DATA;
    packet->length = port->format >> 22;
    packet->hci[0] = packet->hci[1] = packet->hci[2] = 0;
    packet->hci[3] = packet->length;
    packet->clock = radio_link_clock(link);
    if (packet->length != voice->parameters.rx_length) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    uint32_t timing = port->timing;
    uint32_t interval = port->interval;
    uint8_t last = voice_state.bank;
    voice_state.bank = bank;
    if (bank != last && (!(timing & 0x1000) || (interval & 8)))
        voice->rx_count++;
    else
        packet->hci[2] |= BAD_FRAME;
    voice->state = voice->parameters.window < 2;
    voice->max_slots++;
    if (voice->remove_pending || link->packet_offset || voice->discard) {
        if (!voice->remove_pending && !link->packet_offset)
            voice->discard--;
        receive_release(packet);
    } else {
        receive_enqueue(&voice->receive, packet);
    }
    semaphore_post(&link->voice_ready);
}
