#include "profile/report.h"
#include "reconstruction/ram.h"

/* With direct input selected, flush previously visible contacts just once.
 * The normal touch path transmits a changed record three times. */
static unsigned release_contacts(TouchReport *report)
{
    MappingState *state = &controller.mapping;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        controller.tracks[i].released = 0;
        if (controller.previous_active[i] == 1) {
            controller.previous_active[i] = 0;
            state->contacts[i].id = i << 2;
            state->repeats[i] = 3;
        }
    }
    unsigned count = 0;
    for (unsigned i = 0; i < TRACK_COUNT && count < CONTACTS_PER_REPORT; i++) {
        if (!state->repeats[i])
            continue;
        state->repeats[i] = 0;
        report->contacts[count++] = state->contacts[i];
    }
    report->count = count;
    return count;
}

void flashplay_output(TouchReport *report)
{
    MappingState *state = &controller.mapping;
    bool direct = false;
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
            direct = !(controller.touch_alternate & 1);
            if (direct)
                flashplay_send_direct();
            break;
        default:
            if (state->direct_ticks) {
                state->direct_ticks--;
                flashplay_send_direct();
            } else if (state->anchor.locked == 1) {
                state->direct_ticks = UINT8_MAX;
                flashplay_send_direct();
            }
            break;
    }

    if (flashplay_contacts(report, 0)) {
        if (!direct)
            flashplay_send_touch((const uint8_t *)report);
    } else if (controller.le_idle++ >= 601) {
        controller.le_idle = 0;
        controller.le_outstanding = 0;
    }
}
