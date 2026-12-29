#include "sdk/btctrler/radio_tracking.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/sniff_window.h"
#include "driver/br23.h"

/* Received packets between two power requests, for each step of the backoff. */
enum { POWER_FAST_INTERVAL = 10, REQUESTS_PER_STEP = 6 };
static const uint16_t power_intervals[] = {POWER_FAST_INTERVAL, 100, 1000, 5000};

static void track_clock(RadioLink *link)
{
    /* Apply the correction to the descriptor that owned the sample.
     * The subsequent RSSI decision observes the current descriptor. */
    RadioFrame *frame = link->frame;
    link->frequency_error = (int16_t)(link->frequency_error + BT_FREQUENCY_ERROR);
    if (link->frequency_samples <= FREQUENCY_SAMPLES && !--link->frequency_samples) {
        link->frequency_error /= FREQUENCY_SAMPLES;
        frame->primary.pll = RADIO_PLL_CORRECTION(link->frequency_error);
    }
}

static inline void request_power(RadioLink *link, enum LinkPowerAdjustment direction,
                                 uint8_t decreases)
{
    RadioPowerControl *power = &link->power_control;
    unsigned limit = direction == POWER_DECREASE ? LINK_POWER_MINIMUM : LINK_POWER_MAXIMUM;
    uint8_t flags = power->flags;
    if (flags & (LINK_POWER_PENDING | limit))
        return;
    flags |= LINK_POWER_PENDING;
    power->flags = flags;
    uint8_t *count = direction == POWER_DECREASE ? &power->decreases : &power->increases;
    uint8_t attempts = direction == POWER_DECREASE ? decreases : power->increases;
    if (attempts < REQUESTS_PER_STEP) {
        *count = attempts + 1;
        power->flags = flags & ~LINK_POWER_INTERVAL;
    } else {
        unsigned interval;
        if (attempts < 2 * REQUESTS_PER_STEP) {
            interval = 1;
            *count = attempts + 1;
        } else if (attempts < 3 * REQUESTS_PER_STEP) {
            interval = 2;
            *count = attempts + 1;
        } else {
            interval = 3;
        }
        power->flags = (flags & ~LINK_POWER_INTERVAL) | interval << LINK_POWER_INTERVAL_SHIFT;
    }
    controller_post_link(link, 2, LINK_POWER_REQUEST, direction);
    if (direction == POWER_DECREASE) {
        power->increases = 0;
        power->flags &= ~LINK_POWER_MAXIMUM;
    } else {
        power->decreases = 0;
        power->flags &= ~LINK_POWER_MINIMUM;
    }
}

static void power_control(RadioLink *link)
{
    uint8_t direction = radio_frame_agc(link->frame);
    RadioPowerControl *power = &link->power_control;
    uint8_t decreases = power->decreases;
    bool reversed = (decreases && direction == POWER_INCREASE) ||
                    (power->increases && direction == POWER_DECREASE);
    unsigned interval =
        reversed
            ? POWER_FAST_INTERVAL
            : power_intervals[(power->flags & LINK_POWER_INTERVAL) >> LINK_POWER_INTERVAL_SHIFT];
    if (++power->samples > interval) {
        power->samples = 0;
        /* The AGC result is a two-bit choice: hold, decrease or increase. */
        switch (direction & 3) {
            case POWER_DECREASE:
                request_power(link, POWER_DECREASE, decreases);
                break;
            case POWER_INCREASE:
                request_power(link, POWER_INCREASE, decreases);
                break;
            default:
                break;
        }
    }
}

void radio_track_rx(RadioLink *link)
{
    /* A role switch can complete while the receiver samples clock error.
     * Recheck the role before taking a power sample as master. */
    const volatile RadioLink *active = link;
    uint8_t mode = link->mode_flags;
    if ((mode & MODE_AWAKE) && (active->link_flags & LINK_SLAVE)) {
        if (mode & MODE_EXTEND_WINDOW)
            link->extra_window = baseband.window->normal.initial;
        link->window_count = 0;
        radio_sync_rx(link);
    }
    if ((active->link_flags & (LINK_TWS | LINK_SLAVE)) != LINK_TWS)
        track_clock(link);
    if (!active->test_connection && !active->test && !(active->link_flags & LINK_SLAVE))
        power_control(link);
    link->mode_flags &= ~MODE_EXTEND_WINDOW;
}
