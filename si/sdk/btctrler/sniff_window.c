#include "btctrler/sniff_window.h"
#include "btctrler/access_code.h"
#include "btctrler/classic_clock.h"
#include "btctrler/exchange.h"
#include "btctrler/radio_control.h"
#include "btctrler/radio_sleep.h"
#include "btctrler/slots.h"
#include "driver/br23.h"
#include "driver/power.h"

static SniffWindow sniff_window = {.normal = {480, 160}, .low_power = {100, 140}};

/* low_power_get_default_osc_type() */
enum { LOW_POWER_CLOCK = 2 };

/* SniffWindow.policy: leave the clock alone, or choose it by the state of the
 * links. Any other value selects the low-power clock. */
enum { CLOCK_KEEP = 0, CLOCK_BY_LINK = 1 };

enum { MAX_WINDOW_US = 4075 };

/* The slots from the start of the window to the anchor. A slave adds the slots
 * that its window has grown by. */
enum { MASTER_LEAD_SLOTS = 4, SLAVE_LEAD_SLOTS = 2 };

/* RadioFrame.bit_offset. Set after the window is widened. Unknown. */
enum { BIT_OFFSET_BIT_14 = 1 << 14 };

void radio_sniff_init(void)
{
    baseband.window = &sniff_window;
}

int classic_all_sniff(void)
{
    if (page || inquiry)
        return 0;
    uint8_t active = 0, sleeping = 0;
    FOR_EACH_RADIO_LINK(link)
    {
        if (!link->frame)
            continue;
        sleeping += !!(link->mode_flags & MODE_SLEEPING);
        ++active;
    }
    return active == sleeping && active;
}

static void choose_clock(const SniffWindow *settings, uint8_t source)
{
    if (settings->policy == CLOCK_KEEP)
        return;
    uint8_t selected = LOW_POWER_CLOCK;
    if (settings->policy == CLOCK_BY_LINK) {
        selected = source;
        FOR_EACH_RADIO_LINK(link)
        {
            if (link->frame && link->mode_flags & MODE_EXTEND_WINDOW)
                selected = LOW_POWER_CLOCK;
        }
    }
    low_power_reset_osc_type(selected);
    FOR_EACH_RADIO_LINK(link)
    {
        if (link->frame)
            link->current_clock = selected;
    }
}

/* Grow the window by one step, up to the limit. Return the increment. */
static unsigned grow_window(RadioLink *link, const SniffWindow *settings, uint8_t source)
{
    unsigned increment = settings->normal.step;
    if (source == LOW_POWER_CLOCK) {
        if (!link->window_count)
            link->extra_window = 0;
        increment = settings->low_power.step;
    }
    unsigned width = link->extra_window + increment;
    if (width >= MAX_WINDOW_US - BT_RX_WINDOW) {
        width = MAX_WINDOW_US - BT_RX_WINDOW;
        increment = width > link->extra_window ? width - link->extra_window : 0;
    }
    link->extra_window = width;
    return increment;
}

/* Widen the receive window symmetrically. Move its leading edge back by
 * half of the increment, carrying a sub-slot borrow into the link clock. */
static unsigned adjust_window(RadioLink *link, RadioFrame *frame)
{
    link->mode_flags &= ~MODE_AWAKE;
    const SniffWindow *settings = baseband.window;
    uint8_t source = low_power_get_default_osc_type();
    choose_clock(settings, source);
    if (!(link->link_flags & LINK_SLAVE))
        return MASTER_LEAD_SLOTS;

    link->previous_clock = link->current_clock;
    unsigned increment = link->extra_window;
    if (link->mode_flags & MODE_EXTEND_WINDOW)
        increment = grow_window(link, settings, source);
    unsigned width = link->extra_window;
    if (low_power_get_osc_type() == LOW_POWER_CLOCK)
        ++link->window_count;
    unsigned total = BT_RX_WINDOW + width + WINDOW_MARGIN_US;
    int offset = frame->bit_offset & FRAME_BIT_MASK;
    frame->window = total;
    offset -= (int)((increment / 2) % BT_SLOT_US);
    unsigned slots = increment / (2 * BT_SLOT_US);
    if (offset < 0) {
        ++slots;
        offset += BT_SLOT_US;
    }
    frame->bit_offset = offset & FRAME_BIT_MASK;
    link->wide_window = 1;
    frame->bit_offset |= BIT_OFFSET_BIT_14;
    radio_set_offset(frame, (int32_t)(radio_clock_offset(link) + slots));
    return slots + SLAVE_LEAD_SLOTS;
}

unsigned radio_sniff_window(RadioLink *link, SniffAction action)
{
    RadioFrame *frame = link->frame;
    /* The clock offset is sampled even for mode-only transitions. */
    (void)frame->clock_offset_high;
    (void)frame->clock_offset_low;
    switch (action) {
        case SNIFF_START: {
            BT_CONTROL |= CONTROL_REQUEST_SLEEP;
            uint8_t flags = link->mode_flags;
            link->wide_window = 1;
            link->mode_flags = flags | MODE_EXTEND_WINDOW | MODE_AWAKE;
            break;
        }
        case SNIFF_SUSPEND:
            radio_frame_suspend(frame);
            break;
        case SNIFF_ADJUST:
            return adjust_window(link, frame);
        case SNIFF_INIT:
            link->previous_clock = link->current_clock = low_power_get_default_osc_type();
            if (low_power_get_default_osc_type() == LOW_POWER_CLOCK)
                link->extra_window = baseband.window->low_power.initial;
            else
                link->extra_window = baseband.window->normal.initial;
            for (unsigned i = 0; i < sizeof link->window_samples / sizeof link->window_samples[0];
                 ++i)
                link->window_samples[i] = 0;
            link->mode_flags |= MODE_SLEEPING;
            break;
        case SNIFF_END:
            link->mode_flags = (link->mode_flags & ~MODE_SLEEPING) | MODE_AWAKE;
            break;
    }
    return 0;
}

void radio_sniff_configure(const SniffWindow *window)
{
    sniff_window.normal.step = window->normal.step;
    sniff_window.normal.initial = window->normal.initial;
    sniff_window.low_power.step = window->low_power.step;
    sniff_window.low_power.initial = window->low_power.initial;
    sniff_window.policy = window->policy;
}
