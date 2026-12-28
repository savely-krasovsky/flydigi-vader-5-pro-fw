#include "profile/flashplay_state.h"
#include "profile/mapper.h"
#include "profile/report.h"
#include "system/pacing.h"

/* With direct input selected, flush previously visible contacts just once.
 * The normal touch path transmits a changed record three times. */
static uint8_t release_contacts(TouchReport *report)
{
    MappingState *state = &mapper.state;
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        mapper.tracks[i].released = 0;
        if (mapper.previous_active[i] == 1) {
            mapper.previous_active[i] = 0;
            state->contacts[i].id = i << 2;
            state->repeats[i] = 3;
        }
    }
    uint8_t count = 0;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        if (count >= CONTACTS_PER_REPORT)
            break;
        if (!state->repeats[i])
            continue;
        state->repeats[i] = 0;
        const Contact *source = &state->contacts[i];
        Contact *out = &report->contacts[count++];
        out->id = source->id;
        out->x_low = source->x_low;
        out->x_high = source->x_high;
        out->y_low = source->y_low;
        out->y_high = source->y_high;
    }
    report->count = count;
    return count;
}

void flashplay_output(TouchReport *report)
{
    MappingState *state = &mapper.state;
    switch (state->output) {
        case OUTPUT_PAUSED:
            return;
        case OUTPUT_DIRECT:
            flashplay_send_direct();
            if (state->anchor.locked == 1 ? flashplay_contacts(report, 1)
                                          : release_contacts(report))
                flashplay_send_touch((const uint8_t *)report);
            return;
        case OUTPUT_ALTERNATING:
            if (!(mapper.touch_alternate & 1))
                flashplay_send_direct();
            break;
        default:
            if (state->direct_ticks) {
                state->direct_ticks--;
                flashplay_send_direct();
            } else if (state->anchor.locked == 1) {
                /* A locked anchor renews an expired countdown. */
                state->direct_ticks = UINT8_MAX;
                flashplay_send_direct();
            }
            break;
    }

    if (flashplay_contacts(report, 0)) {
        /* A profile update during contact assembly takes effect immediately. */
        if (state->output != OUTPUT_ALTERNATING || (mapper.touch_alternate & 1))
            flashplay_send_touch((const uint8_t *)report);
    } else if (flashplay_state.idle++ >= 601) {
        flashplay_state.idle = 0;
        if (pacing_state()->le_outstanding)
            pacing_set_le_outstanding(0);
    }
}
