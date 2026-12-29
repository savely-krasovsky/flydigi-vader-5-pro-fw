#include "apps/gamepad/profile/touch.h"
#include "apps/gamepad/profile/notification.h"
#include "apps/gamepad/profile/report.h"
#include "apps/gamepad/profile/mapping.h"
#include "system/pacing.h"

enum {
    MIRROR = 4095,
    COORDINATE_MAX = 8191,
    CONTACT_DOWN = 3, /* The two status bits below the number of the contact. */
    FIRST_DELAY_REPORTS = 30
};

static uint8_t touch_delay = FIRST_DELAY_REPORTS;

typedef struct {
    uint16_t x, y;
} Position;

static Position position(const MotionTrack *track, uint8_t orientation)
{
    int x = (int16_t)track->x / 2, y = (int16_t)track->y / 2;
    int horizontal = x, vertical = y;
    switch (orientation) {
        case ORIENTATION_CLOCKWISE:
            horizontal = MIRROR - y;
            vertical = x;
            break;
        case ORIENTATION_COUNTERCLOCKWISE:
            horizontal = y;
            vertical = MIRROR - x;
            break;
        case ORIENTATION_REVERSED:
            horizontal = MIRROR - x;
            vertical = MIRROR - y;
            break;
        default:
            break;
    }
    if (horizontal < 0)
        horizontal = 0;
    else if (horizontal > COORDINATE_MAX)
        horizontal = COORDINATE_MAX;
    if (vertical < 0)
        vertical = 0;
    else if (vertical > COORDINATE_MAX)
        vertical = COORDINATE_MAX;
    return (Position){horizontal, vertical};
}

/* Each changed byte replenishes the retry count before it becomes visible. */
#define UPDATE_CONTACT(remaining, field, value)                                                    \
    do {                                                                                           \
        unsigned next = (value);                                                                   \
        if ((field) != next) {                                                                     \
            (remaining) = TRANSMISSIONS;                                                           \
            (field) = next;                                                                        \
        }                                                                                          \
    } while (0)

uint8_t flashplay_contacts(Mapper *mapper, Mapping *mapping, TouchReport *report, unsigned filter)
{
    MappingState *state = &mapper->state;
    report->reserved = 0;
    uint8_t orientation = mapping->axis_mode;
    MotionTrack *track = mapper->tracks;
    for (unsigned i = 0; i != TRACK_COUNT; i++, track++) {
        Contact *cached = &state->contacts[i];
        unsigned id = contact_id(i);
        track->released = 0;

        /* A release keeps the previous coordinates and drops both status bits. */
        if (filter == ANCHOR_CONTACT && track->type != MAP_CENTER &&
            track->type != MAP_CENTER_HELD) {
            UPDATE_CONTACT(state->repeats[i], cached->id, id);
            continue;
        }
        uint8_t active = track->active;
        mapper->previous_active[i] = active;
        if (active == 1) {
            Position point = position(track, orientation);
            if (track->type == MAP_REPEAT)
                state->repeats[i] = TRANSMISSIONS;
            id |= CONTACT_DOWN;
            UPDATE_CONTACT(state->repeats[i], cached->id, id);
            UPDATE_CONTACT(state->repeats[i], cached->x_low, (uint8_t)point.x);
            UPDATE_CONTACT(state->repeats[i], cached->x_high, point.x >> 8);
            UPDATE_CONTACT(state->repeats[i], cached->y_low, (uint8_t)point.y);
            UPDATE_CONTACT(state->repeats[i], cached->y_high, point.y >> 8);
        } else {
            if (track->type == MAP_REPEAT)
                state->repeats[i] = TRANSMISSIONS;
            UPDATE_CONTACT(state->repeats[i], cached->id, id);
        }
    }

    uint8_t count = 0;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        if (count >= CONTACTS_PER_REPORT)
            break;
        if (!state->repeats[i])
            continue;
        state->repeats[i]--;
        contact_copy(&report->contacts[count++], &state->contacts[i]);
    }
    report->count = count;
    return count;
}

#undef UPDATE_CONTACT

void flashplay_send_touch(FlashplayState *flashplay, const uint8_t *report)
{
    if (touch_delay) {
        touch_delay--;
        return;
    }
    if (pacing_state()->le_outstanding >= FLASHPLAY_PENDING_LIMIT)
        return;
    flashplay->idle = 0;
    pacing_set_le_outstanding(pacing_state()->le_outstanding + 1);
    att_notify_touch(report, TOUCH_REPORT_SIZE);
}
