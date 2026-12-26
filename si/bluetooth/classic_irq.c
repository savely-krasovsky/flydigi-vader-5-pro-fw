#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"
#include "driver/br23.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/radio_config.h"

void classic_cancel_sleep(void)
{
    baseband.power.deadline = 0;
    radio_rearm_sleep();
}

static void supervise(uint32_t now)
{
    enum { SNIFF = 2, BOOST_DELAY = 1000, SNIFF_GRACE = 6400, TIMEOUT_EVENT = 3 };
    ListHead *head = &baseband.links;
    for (ListHead *item = head->next; item != head; item = item->next) {
        RadioLink *link = (RadioLink *)item;
        if (!link->frame)
            continue;
        uint16_t timeout = link->supervision_timeout;
        if (!timeout)
            continue;
        int32_t elapsed = classic_clock_elapsed(link->supervision_start, now);
        if (elapsed >= BOOST_DELAY) {
            radio_set_power(link, false, RADIO_LEVELS - 1);
            timeout = link->supervision_timeout;
        }
        if (link->mode_flags & SNIFF)
            elapsed -= SNIFF_GRACE;
        if (timeout <= elapsed) {
            classic_cancel_sleep();
            if (!controller_post_link(link, 1, TIMEOUT_EVENT))
                link->supervision_timeout = 0;
        }
    }
}

INTERRUPT void classic_clock_irq(void)
{
    supervise(classic_clock());
    for (unsigned i = 0; i < CLASSIC_TIMERS; ++i) {
        if (!(BT_SLOT_TIMERS->control & (1u << (i + TIMER_PENDING))))
            continue;
        BT_SLOT_TIMERS->control |= 1u << (i + TIMER_ACK);
        unsigned mask = 1u << i;
        if (!(BT_SLOT_TIMERS->control & mask))
            continue;
        BT_SLOT_TIMERS->control &= ~mask;
        if (slot_timer_fire(i))
            baseband.timers_used &= ~mask;
    }
}
