#include "sdk/btctrler/voice_schedule.h"
#include "sdk/btctrler/activity.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/voice.h"
#include "sdk/btctrler/voice_dma.h"
#include "sdk/btctrler/voice_port.h"
#include "driver/br23.h"
#include "kernel/fault.h"

/* Bits of a schedule word: the voice channel may receive or transmit. */
enum { SLOT_VOICE_RX_BIT = 15, SLOT_VOICE_TX_BIT = 11 };

/* A peer that was silent for 1.5 seconds takes PEER_SLOTS from the retry window. */
enum { PEER_SILENCE_SLOTS = 2400, PEER_SLOTS = 2 };

enum { YIELD_SLOTS = 4, RETRY_DELAY_SLOTS = 2 };

int radio_voice_yield(RadioLink *link)
{
    if (!radio_multiple_links())
        return 0;
    EscoLink *voice = link->esco;
    if (!voice->pending_yields)
        return 0;
    voice->pending_yields = 0;
    uint8_t slots = YIELD_SLOTS;
    if (voice->parameters.interval != ESCO_EV3_INTERVAL) {
        slots = voice->parameters.interval - voice->parameters.window - 2 * voice->slot +
                voice->window_reduction;
        slots -= slots > 2;
    }
    activity_run_others(&link->activity, slots);
    return 1;
}

void radio_voice_schedule(unsigned mask, bool transmit, bool receive)
{
    radio_voice_slots(mask);
    radio_schedule_bit(SLOT_VOICE_RX_BIT, receive);
    radio_schedule_bit(SLOT_VOICE_TX_BIT, transmit);
}

/* The active eSCO link can change while reading the slot clock or
 * scheduling another link. Use the current owner to arm each timer. */
static void retry_window(RadioLink *link)
{
    EscoLink *voice = link->esco;
    voice->retry_state = VOICE_RETRY_END;
    uint32_t now = classic_clock();
    if (radio_multiple_links()) {
        FOR_EACH_RADIO_LINK(other)
        {
            if (other == link)
                continue;

            int32_t elapsed = classic_clock_elapsed(other->supervision_start, now);
            voice = link->esco;
            if (elapsed > PEER_SILENCE_SLOTS && voice->parameters.window > PEER_SLOTS)
                voice->window_reduction = PEER_SLOTS;
            else
                voice->window_reduction = 0;
        }
    } else {
        link->esco->window_reduction = 0;
    }
    voice = link->esco;
    slot_timer_reset(voice->retry_timer, voice->parameters.window - voice->window_reduction);
    radio_voice_schedule(VOICE_SLOTS_WINDOW, false, true);
}

/* Ask the other links for single-slot packets, once per request period. The
 * age belongs to the voice link that was current before the question. */
static bool limit_other_links(EscoLink *voice)
{
    if (voice->slot_request_age < VOICE_SLOT_REQUEST_PERIOD)
        return false;
    voice->slot_request_age = 0;
    FOR_EACH_RADIO_LINK(other)
    {
        if (other->state && other->max_slots != 1)
            controller_post_link(other, 2, LINK_LIMIT_SLOTS, 1);
    }
    return true;
}

static void start_retry(RadioLink *link, EscoLink *voice)
{
    if (voice->type != LINK_TYPE_ESCO) {
        voice->retry_state = VOICE_RETRY_IDLE;
        radio_voice_schedule(VOICE_SLOTS_IDLE, false, false);
        radio_voice_yield(link);
        if (limit_other_links(link->esco))
            slot_timer_reset(link->esco->retry_timer, RETRY_DELAY_SLOTS);
    } else if (voice->parameters.interval != ESCO_EV3_INTERVAL) {
        retry_window(link);
    } else if (radio_voice_yield(link)) {
        link->esco->retry_state = VOICE_RETRY_IDLE;
        radio_voice_schedule(VOICE_SLOTS_IDLE, false, false);
    } else {
        voice = link->esco;
        voice->retry_state = VOICE_RETRY_END;
        slot_timer_reset(voice->retry_timer, voice->parameters.window);
        radio_voice_schedule(VOICE_SLOTS_WINDOW, false, true);
    }
}

/* The sequence number has to differ from the one of the last packet. */
static void advance_sequence(void)
{
    VoicePort *port = &BT_VOICE[0];
    uint32_t sequence = port->format & VOICE_SEQUENCE;
    if (sequence == baseband.last_sequence) {
        if (port->format & VOICE_SEQUENCE)
            port->format &= ~VOICE_SEQUENCE;
        else
            port->format |= VOICE_SEQUENCE;
        sequence = port->format & VOICE_SEQUENCE;
    }
    baseband.last_sequence = sequence;
}

static void end_retry(RadioLink *link)
{
    radio_voice_schedule(VOICE_SLOTS_IDLE, false, false);
    advance_sequence();
    limit_other_links(link->esco);
    radio_voice_yield(link);
    link->esco->retry_state = VOICE_RETRY_IDLE;
}

void radio_voice_retry(void *context)
{
    RadioLink *link = context;
    EscoLink *voice = link->esco;
    if (!voice) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    switch (voice->retry_state) {
        case VOICE_RETRY_START:
            start_retry(link, voice);
            break;
        case VOICE_RETRY_END:
            end_retry(link);
            break;
        default:
            break;
    }
}
