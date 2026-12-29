#include "apps/gamepad/profile/report.h"
#include "apps/gamepad/link/wire.h"
#include "include_lib/btstack/flashplay.h"
#include "include_lib/btstack/notification.h"
#include "apps/gamepad/profile/mapping.h"
#include "apps/gamepad/profile/touch.h"
#include "system/connection.h"
#include "system/pacing.h"
#include <string.h>

enum { ORIGIN_LOCKED = 1u << 0, ORIGIN_PRESSED = 1u << 1, DIRECT_MARKER = 0xfe };
enum { IDLE_REPORTS = 601 };

typedef struct {
    uint8_t x, middle, y;
} Coordinate;

typedef struct {
    uint8_t axes[4], buttons[2], triggers[2], extra, system, reserved;
    Coordinate gyro, origin;
    uint8_t flags, marker, end;
} DirectReport;

_Static_assert(sizeof(DirectReport) == 20 && offsetof(DirectReport, buttons) == 4 &&
                   offsetof(DirectReport, triggers) == 6 && offsetof(DirectReport, gyro) == 11 &&
                   offsetof(DirectReport, origin) == 14 && offsetof(DirectReport, flags) == 17,
               "Direct input report");

/* The gyro pair is signed. The anchor uses unsigned screen coordinates.
 * Each field contributes twelve bits, with the middle byte shared. */
static inline Coordinate pack_origin(uint16_t x, uint16_t y)
{
    return (Coordinate){x, ((x >> 8) & 15) | ((uint32_t)(int16_t)y << 4), y >> 4};
}

static inline Coordinate pack_gyro(int16_t x, int16_t y)
{
    return (Coordinate){x, (((uint16_t)x >> 8) & 15) | ((uint32_t)y << 4), y >> 4};
}

void flashplay_send(FlashplayState *flashplay, const uint8_t *data, unsigned length)
{
    if (!connection_state()->interrupt_state ||
        pacing_state()->le_outstanding >= FLASHPLAY_PENDING_LIMIT)
        return;
    flashplay->idle = 0;
    pacing_set_le_outstanding(pacing_state()->le_outstanding + 1);
    att_notify_input(data, length);
}

void flashplay_send_direct(Mapper *mapper, FlashplayState *flashplay)
{
    const FlashplayInput *input = &flashplay->input;
    /* Buttons belong to the sample preceding the two ROM copies.
     * The gyro and anchor can change during those transfers. */
    uint32_t buttons = input->buttons;
    DirectReport report;
    memcpy(report.axes, input->axes, sizeof report.axes);
    report.buttons[0] = buttons;
    report.buttons[1] = buttons >> 8;
    memcpy(report.triggers, input->triggers, sizeof report.triggers);
    report.extra = (buttons >> 24) & 0x7f;
    report.system = buttons >> 16;
    report.reserved = 0;
    report.gyro = pack_gyro(input->gyro_x, input->gyro_y);

    const MotionAnchor *anchor = &mapper->state.anchor;
    Coordinate position = {0, 0, 0};
    uint8_t flags = 0;
    if (anchor->locked == 1) {
        position = pack_origin(anchor->x, anchor->y);
        flags = anchor->pressed == 1 ? ORIGIN_LOCKED | ORIGIN_PRESSED : ORIGIN_LOCKED;
    }
    report.origin = position;
    report.flags = flags;
    report.marker = DIRECT_MARKER;
    report.end = 0;
    flashplay_send(flashplay, (const uint8_t *)&report, sizeof report);
}

/* With direct input selected, flush previously visible contacts just once.
 * The normal touch path transmits a changed record three times. */
static uint8_t release_contacts(Mapper *mapper, TouchReport *report)
{
    MappingState *state = &mapper->state;
    for (uint8_t i = 0; i < TRACK_COUNT; i++) {
        mapper->tracks[i].released = 0;
        if (mapper->previous_active[i] == 1) {
            mapper->previous_active[i] = 0;
            state->contacts[i].id = contact_id(i);
            state->repeats[i] = TRANSMISSIONS;
        }
    }
    uint8_t count = 0;
    for (unsigned i = 0; i < TRACK_COUNT; i++) {
        if (count >= CONTACTS_PER_REPORT)
            break;
        if (!state->repeats[i])
            continue;
        state->repeats[i] = 0;
        contact_copy(&report->contacts[count++], &state->contacts[i]);
    }
    report->count = count;
    return count;
}

void flashplay_output(Mapper *mapper, Mapping *mapping, FlashplayState *flashplay,
                      TouchReport *report)
{
    MappingState *state = &mapper->state;
    switch (state->output) {
        case OUTPUT_PAUSED:
            return;
        case OUTPUT_DIRECT:
            flashplay_send_direct(mapper, flashplay);
            if (state->anchor.locked == 1
                    ? flashplay_contacts(mapper, mapping, report, ANCHOR_CONTACT)
                    : release_contacts(mapper, report))
                flashplay_send_touch(flashplay, (const uint8_t *)report);
            return;
        case OUTPUT_ALTERNATING:
            if (!(mapper->touch_alternate & 1))
                flashplay_send_direct(mapper, flashplay);
            break;
        default:
            if (state->direct_ticks) {
                state->direct_ticks--;
                flashplay_send_direct(mapper, flashplay);
            } else if (state->anchor.locked == 1) {
                /* A locked anchor renews an expired countdown. */
                state->direct_ticks = UINT8_MAX;
                flashplay_send_direct(mapper, flashplay);
            }
            break;
    }

    if (flashplay_contacts(mapper, mapping, report, ALL_CONTACTS)) {
        /* A profile update during contact assembly takes effect immediately. */
        if (state->output != OUTPUT_ALTERNATING || (mapper->touch_alternate & 1))
            flashplay_send_touch(flashplay, (const uint8_t *)report);
    } else if (flashplay->idle++ >= IDLE_REPORTS) {
        /* Nothing was sent for so long that the packets in flight must be lost. */
        flashplay->idle = 0;
        if (pacing_state()->le_outstanding)
            pacing_set_le_outstanding(0);
    }
}

_Static_assert(FLASHPLAY_SERIAL_SIZE == SERIAL_SIZE + 3,
               "Flashplay selector, Main serial number and checksum");

const uint8_t profile_serial_reply[16] = {FLASHPLAY_READ_IDENTITY, IDENTITY_SERIAL};

void flashplay_status(Mapper *mapper, FlashplayState *flashplay, const uint8_t *id, uint8_t level,
                      uint8_t major, uint8_t minor)
{
    uint8_t reply[] = {FLASHPLAY_SET_MODE,
                       FLASHPLAY_STATUS,
                       id[0],
                       id[1],
                       id[2],
                       id[3],
                       0xff,
                       0xff,
                       level,
                       0,
                       !!flashplay->mapping_mode,
                       1,
                       mapper->state.output,
                       0x82,
                       0x69,
                       0,
                       major,
                       minor,
                       0xfd,
                       0x10};
    flashplay_send(flashplay, reply, sizeof reply);
}
