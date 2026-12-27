#include "profile/report.h"
#include "bluetooth/notification.h"
#include "reconstruction/ram.h"
#include "reconstruction/startup.h"

enum { MIRROR = 4095, COORDINATE_MAX = 8191, TRANSMISSIONS = 3, CONTACT_DOWN = 3 };

static uint8_t touch_delay = 30;

typedef struct {
    uint16_t x, y;
} Position;

static Position position(const MotionTrack *track, uint8_t orientation)
{
    int x = (int16_t)track->x / 2, y = (int16_t)track->y / 2;
    int16_t horizontal = x, vertical = y;
    switch (orientation) {
        case 0:
            horizontal = MIRROR - y;
            vertical = x;
            break;
        case 2:
            horizontal = y;
            vertical = MIRROR - x;
            break;
        case 3:
            horizontal = MIRROR - x;
            vertical = MIRROR - y;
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

uint8_t flashplay_contacts(TouchReport *report, unsigned filter)
{
    MappingState *state = &controller.mapping;
    report->reserved = 0;
    uint8_t orientation = startup.mapping.axis_mode;
    MotionTrack *track = controller.tracks;
    for (unsigned i = 0; i != TRACK_COUNT; i++, track++) {
        Contact *cached = &state->contacts[i];
        unsigned id = i << 2;
        track->released = 0;

        /* A release keeps the previous coordinates and drops both status bits. */
        if (filter == 1 && track->type != MAP_CENTER && track->type != MAP_CENTER_HELD) {
            UPDATE_CONTACT(state->repeats[i], cached->id, id);
            continue;
        }
        uint8_t active = track->active;
        controller.previous_active[i] = active;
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

#undef UPDATE_CONTACT

void flashplay_send_touch(const uint8_t *report)
{
    if (touch_delay) {
        touch_delay--;
        return;
    }
    if (controller.le_outstanding >= FLASHPLAY_PENDING_LIMIT)
        return;
    controller.le_idle = 0;
    controller.le_outstanding++;
    att_notify_touch(report, TOUCH_REPORT_SIZE);
}

int att_notify_touch(const uint8_t *data, unsigned length)
{
    return att_notify_value(ATT_TOUCH_VALUE, data, length);
}
