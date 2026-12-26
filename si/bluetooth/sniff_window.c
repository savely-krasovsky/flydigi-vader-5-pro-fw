#include "bluetooth/sniff_window.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "driver/br23.h"
#include "driver/power.h"
#include <string.h>

enum {
    AWAKE = 1,
    SLEEPING = 2,
    EXTEND_WINDOW = 8,
    SLAVE = 8,
    LOW_POWER_CLOCK = 2,
    MAX_WINDOW = 4075,
    SLOT_US = 625,
};

static void choose_clock(const SniffWindow *settings, uint8_t source)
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
static unsigned adjust_window(RadioLink *link, RadioFrame *frame)
{
    const SniffWindow *settings = baseband.window;
    uint8_t source = power.sleep_clock;
    link->mode_flags &= ~AWAKE;
    choose_clock(settings, source);
    if (!(link->link_flags & SLAVE))
        return 4;

    link->previous_clock = link->current_clock;
    unsigned increment = link->extra_window;
    unsigned width = increment;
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
    }
    if (power.source == LOW_POWER_CLOCK)
        ++link->window_count;
    unsigned total = BT_RX_WINDOW + width + 20;
    int offset = frame->bit_offset & 0x3ff;
    frame->window = total;
    offset -= (increment / 2) % SLOT_US;
    unsigned slots = increment / (2 * SLOT_US);
    if (offset < 0) {
        offset += SLOT_US;
        ++slots;
    }
    frame->bit_offset = offset & 0x3ff;
    link->wide_window = 1;
    frame->bit_offset |= 1u << 14;
    radio_set_offset(frame, radio_clock_offset(link) + slots);
    return slots + 2;
}

unsigned radio_sniff_window(RadioLink *link, SniffAction action)
{
    RadioFrame *frame = link->frame;
    /* The clock offset is sampled even for mode-only transitions. */
    (void)frame->clock_offset_high;
    (void)frame->clock_offset_low;
    switch (action) {
        case SNIFF_START:
            BT_CONTROL |= 1 << 10;
            link->wide_window = 1;
            link->mode_flags |= EXTEND_WINDOW | AWAKE;
            break;
        case SNIFF_SUSPEND:
            radio_frame_suspend(frame);
            break;
        case SNIFF_ADJUST:
            return adjust_window(link, frame);
        case SNIFF_INIT:
            link->current_clock = link->previous_clock = power.sleep_clock;
            link->extra_window = power.sleep_clock == LOW_POWER_CLOCK
                                     ? baseband.window->low_power.initial
                                     : baseband.window->normal.initial;
            memset(link->window_samples, 0, sizeof link->window_samples);
            link->mode_flags |= SLEEPING;
            break;
        case SNIFF_END:
            link->mode_flags = (link->mode_flags & ~SLEEPING) | AWAKE;
            break;
    }
    return 0;
}

static SniffWindow sniff_window = {.normal = {480, 160}, .low_power = {100, 140}};

void radio_sniff_configure(const SniffWindow *window)
{
    sniff_window.normal = window->normal;
    sniff_window.low_power = window->low_power;
    sniff_window.policy = window->policy;
}

void radio_sniff_init(void)
{
    baseband.window = &sniff_window;
}
