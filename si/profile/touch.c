#include "profile/report.h"
#include "bluetooth/notification.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { MIRROR = 4095, COORDINATE_MAX = 8191, TRANSMISSIONS = 3, CONTACT_DOWN = 3 };

static uint8_t touch_delay = 30;

static uint16_t clip(int value)
{
    if (value < 0)
        return 0;
    if (value > COORDINATE_MAX)
        return COORDINATE_MAX;
    return value;
}

static Contact contact(const MotionTrack *track, unsigned id, unsigned orientation)
{
    int x = (int16_t)track->x / 2, y = (int16_t)track->y / 2;
    int horizontal = x, vertical = y;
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
    uint16_t a = clip(horizontal), b = clip(vertical);
    return (Contact){id | CONTACT_DOWN, a, a >> 8, b, b >> 8};
}

static void update(unsigned index, unsigned filter)
{
    MappingState *state = &controller.mapping;
    MotionTrack *track = &controller.tracks[index];
    track->released = 0;
    Contact *cached = &state->contacts[index];
    unsigned id = index << 2;
    /* A release keeps the previous coordinates and drops both status bits. */
    Contact next = *cached;
    next.id = id;
    if (filter != 1 || track->type == MAP_CENTER || track->type == MAP_CENTER_HELD) {
        controller.previous_active[index] = track->active;
        if (track->type == MAP_REPEAT)
            state->repeats[index] = TRANSMISSIONS;
        if (track->active == 1)
            next = contact(track, id, mapping.axis_mode);
    }
    if (memcmp(cached, &next, sizeof next)) {
        state->repeats[index] = TRANSMISSIONS;
        *cached = next;
    }
}

unsigned flashplay_contacts(TouchReport *report, unsigned filter)
{
    MappingState *state = &controller.mapping;
    report->reserved = 0;
    for (unsigned i = 0; i < TRACK_COUNT; i++)
        update(i, filter);

    unsigned count = 0;
    for (unsigned i = 0; i < TRACK_COUNT && count < CONTACTS_PER_REPORT; i++) {
        if (!state->repeats[i])
            continue;
        state->repeats[i]--;
        report->contacts[count++] = state->contacts[i];
    }
    report->count = count;
    return count;
}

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
