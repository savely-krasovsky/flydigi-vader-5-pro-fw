#include "bluetooth/sniff_window.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "driver/br23.h"
#include "driver/power.h"
#include "reconstruction/startup.h"

enum {
    AWAKE = 1,
    SLEEPING = 2,
    EXTEND_WINDOW = 8,
    SLAVE = 8,
    LOW_POWER_CLOCK = 2,
    MAX_WINDOW = 4075,
    SLOT_US = 625,
};

/* BR23 keeps the sniff policy and its native clock operations in
 * classic_rf_code alongside the Classic slot manager. */
CLASSIC_RF_CODE void radio_sniff_init(void)
{
    baseband.window = &startup.window;
}

CLASSIC_RF_CODE int classic_all_sniff(void)
{
    if (page || inquiry)
        return 0;
    uint8_t active = 0, sleeping = 0;
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (!link->frame)
            continue;
        sleeping += !!(link->mode_flags & SLEEPING);
        ++active;
    }
    return active == sleeping && active;
}

CLASSIC_RF_CODE void radio_set_offset(RadioFrame *frame, int32_t offset)
{
    uint32_t mask = (1u << 27) - 1;
    uint32_t value = offset < 0 ? (uint32_t)offset | ~mask : (uint32_t)offset & mask;
    frame->clock_offset_low = value;
    frame->clock_offset_high = value >> 16;
}

static CLASSIC_RF_CODE void choose_clock(const SniffWindow *settings, uint8_t source)
{
    if (!settings->policy)
        return;
    uint8_t selected = LOW_POWER_CLOCK;
    if (settings->policy == 1) {
        selected = source;
        for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
            RadioLink *link = (RadioLink *)item;
            if (link->frame && link->mode_flags & EXTEND_WINDOW)
                selected = LOW_POWER_CLOCK;
        }
    }
    power.source = selected;
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *link = (RadioLink *)item;
        if (link->frame)
            link->current_clock = selected;
    }
}

/* Widen the receive window symmetrically. Move its leading edge back by
 * half of the increment, carrying a sub-slot borrow into the link clock. */
static CLASSIC_RF_CODE unsigned adjust_window(RadioLink *link, RadioFrame *frame)
{
    link->mode_flags &= ~AWAKE;
    const SniffWindow *settings = baseband.window;
    uint8_t source = power.sleep_clock;
    choose_clock(settings, source);
    if (!(link->link_flags & SLAVE))
        return 4;

    link->previous_clock = link->current_clock;
    unsigned increment, width;
    if (link->mode_flags & EXTEND_WINDOW) {
        increment = settings->normal.step;
        if (source == LOW_POWER_CLOCK) {
            if (!link->window_count)
                link->extra_window = 0;
            increment = settings->low_power.step;
        }
        width = link->extra_window + increment;
        if (width >= MAX_WINDOW - BT_RX_WINDOW) {
            width = MAX_WINDOW - BT_RX_WINDOW;
            increment = width > link->extra_window ? width - link->extra_window : 0;
        }
        link->extra_window = width;
    } else {
        width = increment = link->extra_window;
    }
    if (power.source == LOW_POWER_CLOCK)
        ++link->window_count;
    unsigned total = BT_RX_WINDOW + width + 20;
    int offset = frame->bit_offset & 0x3ff;
    frame->window = total;
    offset -= (increment / 2) % SLOT_US;
    unsigned slots = increment / (2 * SLOT_US);
    if (offset < 0) {
        ++slots;
        offset += SLOT_US;
    }
    frame->bit_offset = offset & 0x3ff;
    link->wide_window = 1;
    frame->bit_offset |= 1u << 14;
    radio_set_offset(frame, radio_clock_offset(link) + slots);
    return slots + 2;
}

CLASSIC_RF_CODE unsigned radio_sniff_window(RadioLink *link, SniffAction action)
{
    RadioFrame *frame = link->frame;
    /* The clock offset is sampled even for mode-only transitions. */
    (void)frame->clock_offset_high;
    (void)frame->clock_offset_low;
    switch (action) {
        case SNIFF_START: {
            BT_CONTROL |= 1 << 10;
            uint8_t flags = link->mode_flags;
            link->wide_window = 1;
            link->mode_flags = flags | EXTEND_WINDOW | AWAKE;
            break;
        }
        case SNIFF_SUSPEND:
            radio_frame_suspend(frame);
            break;
        case SNIFF_ADJUST:
            return adjust_window(link, frame);
        case SNIFF_INIT:
            link->previous_clock = link->current_clock = power.sleep_clock;
            if (power.sleep_clock == LOW_POWER_CLOCK)
                link->extra_window = baseband.window->low_power.initial;
            else
                link->extra_window = baseband.window->normal.initial;
            for (unsigned i = 0; i < sizeof link->window_samples / sizeof link->window_samples[0];
                 ++i)
                link->window_samples[i] = 0;
            link->mode_flags |= SLEEPING;
            break;
        case SNIFF_END:
            link->mode_flags = (link->mode_flags & ~SLEEPING) | AWAKE;
            break;
    }
    return 0;
}

CLASSIC_RF_CODE uint32_t radio_native_clock(void)
{
    return classic_clock();
}
