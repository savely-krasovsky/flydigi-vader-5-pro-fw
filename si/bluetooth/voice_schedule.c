#include "bluetooth/voice.h"
#include "bluetooth/activity.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/slot_mask.h"
#include "bluetooth/slot_timer.h"
#include "driver/br23.h"
#include "system/fault.h"

void radio_voice_schedule(unsigned mask, bool transmit, bool receive)
{
    radio_voice_slots(mask);
    radio_schedule_bit(15, receive);
    radio_schedule_bit(11, transmit);
}

int radio_voice_yield(RadioLink *link)
{
    if (!radio_multiple_links())
        return 0;
    EscoLink *voice = link->esco;
    if (!voice->adjust_window)
        return 0;
    voice->adjust_window = 0;
    uint8_t slots = 4;
    if (voice->parameters.interval != 6) {
        slots = voice->parameters.interval - voice->parameters.window - 2 * voice->slot +
                voice->remote_toggle;
        if (slots > 2)
            slots--;
    }
    activity_run_others(&link->activity, slots);
    return 1;
}

static void request_slots(EscoLink *voice)
{
    voice->max_slots = 0;
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (link->state && link->max_slots != 1)
            controller_post_link(link, 2, 6, 1);
    }
}

static void retry_window(RadioLink *link)
{
    EscoLink *voice = link->esco;
    voice->state = 1;
    uint32_t now = classic_clock();
    if (radio_multiple_links()) {
        for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
            RadioLink *other = (RadioLink *)entry;
            if (other != link) {
                int32_t elapsed = classic_clock_elapsed(other->supervision_start, now);
                voice->remote_toggle = elapsed > 2400 && voice->parameters.window > 2 ? 2 : 0;
            }
        }
    } else {
        voice->remote_toggle = 0;
    }
    slot_timer_reset(voice->retry_timer, voice->parameters.window - voice->remote_toggle);
    radio_voice_schedule(0, false, true);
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
    if (voice->state == 1) {
        radio_voice_schedule(3, false, false);
        VoicePort *port = &BT_VOICE[0];
        uint32_t sequence = port->format & 8;
        if (sequence == baseband.last_sequence) {
            if (port->format & 8)
                port->format &= ~8u;
            else
                port->format |= 8;
            sequence = port->format & 8;
        }
        baseband.last_sequence = sequence;
        if (voice->max_slots > 20)
            request_slots(voice);
        radio_voice_yield(link);
        voice->state = 255;
    } else if (voice->state == 0) {
        if (voice->type != 2) {
            voice->state = 255;
            radio_voice_schedule(3, false, false);
            radio_voice_yield(link);
            if (voice->max_slots > 20) {
                request_slots(voice);
                slot_timer_reset(voice->retry_timer, 2);
            }
        } else if (voice->parameters.interval != 6) {
            retry_window(link);
        } else if (radio_voice_yield(link)) {
            voice->state = 255;
            radio_voice_schedule(3, false, false);
        } else {
            voice->state = 1;
            slot_timer_reset(voice->retry_timer, voice->parameters.window);
            radio_voice_schedule(0, false, true);
        }
    }
}
