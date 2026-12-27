#include "bluetooth/voice.h"
#include "bluetooth/activity.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/slot_mask.h"
#include "bluetooth/slot_timer.h"
#include "driver/br23.h"
#include "system/fault.h"

/* Adjacent eSCO arbitration and retry entries in the SDK Classic RF section. */
#pragma code_seg(".text.classic_rf_code.retry")

int radio_voice_yield(RadioLink *link)
{
    if (!radio_multiple_links())
        return 0;
    EscoLink *voice = link->esco;
    if (!voice->pending_yields)
        return 0;
    voice->pending_yields = 0;
    uint8_t slots = 4;
    if (voice->parameters.interval != 6) {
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
    radio_schedule_bit(15, receive);
    radio_schedule_bit(11, transmit);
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
            if (elapsed > 2400 && voice->parameters.window > 2)
                voice->window_reduction = 2;
            else
                voice->window_reduction = 0;
        }
    } else {
        link->esco->window_reduction = 0;
    }
    voice = link->esco;
    slot_timer_reset(voice->retry_timer, voice->parameters.window - voice->window_reduction);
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
    switch (voice->retry_state) {
        case VOICE_RETRY_START:
            if (voice->type != 2) {
                voice->retry_state = VOICE_RETRY_IDLE;
                radio_voice_schedule(3, false, false);
                radio_voice_yield(link);
                voice = link->esco;
                if (voice->slot_request_age >= VOICE_SLOT_REQUEST_PERIOD) {
                    voice->slot_request_age = 0;
                    FOR_EACH_RADIO_LINK(other)
                    {
                        if (other->state && other->max_slots != 1)
                            controller_post_link(other, 2, LINK_LIMIT_SLOTS, 1);
                    }
                    slot_timer_reset(link->esco->retry_timer, 2);
                }
            } else if (voice->parameters.interval != 6) {
                retry_window(link);
            } else if (radio_voice_yield(link)) {
                link->esco->retry_state = VOICE_RETRY_IDLE;
                radio_voice_schedule(3, false, false);
            } else {
                voice = link->esco;
                voice->retry_state = VOICE_RETRY_END;
                slot_timer_reset(voice->retry_timer, voice->parameters.window);
                radio_voice_schedule(0, false, true);
            }
            break;
        case VOICE_RETRY_END: {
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
            voice = link->esco;
            if (voice->slot_request_age >= VOICE_SLOT_REQUEST_PERIOD) {
                voice->slot_request_age = 0;
                FOR_EACH_RADIO_LINK(other)
                {
                    if (other->state && other->max_slots != 1)
                        controller_post_link(other, 2, LINK_LIMIT_SLOTS, 1);
                }
            }
            radio_voice_yield(link);
            link->esco->retry_state = VOICE_RETRY_IDLE;
            break;
        }
    }
}

#pragma code_seg()
