#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_frame.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/slots.h"
#include "driver/br23.h"
#include "kernel/task_timer.h"

enum { CLOCK_LIMIT = 0x41eb000 };

uint32_t classic_bit_clock(void)
{
    return BT_BIT_CLOCK;
}

/* At equal timestamps the controller counts a full clock revolution. */
bool classic_clock_ahead(uint32_t target, uint32_t now)
{
    if ((int32_t)target <= (int32_t)now)
        target += CLASSIC_CLOCK_WRAP;
    return (int32_t)(target - now) < CLOCK_LIMIT;
}

int32_t classic_clock_elapsed(uint32_t start, uint32_t now)
{
    /* The wrapped path retains the half-slot bit. */
    if ((int32_t)now >= (int32_t)start)
        return (now - start) & 0x0ffffffe;
    return CLASSIC_CLOCK_WRAP - start + now;
}

void slot_timer_disable(uint8_t index)
{
    BT_SLOT_TIMERS->control &= ~(1u << index);
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
}

void classic_cancel_supervision(void)
{
    interrupt_lock();
    if (baseband.supervision_timer) {
        timer_user_cancel(baseband.supervision_timer);
        baseband.supervision_timer = 0;
    }
    interrupt_unlock();
}

uint32_t classic_clock_add(uint32_t clock, uint32_t slots)
{
    uint32_t end = clock + slots;
    if ((int32_t)end >= CLASSIC_CLOCK_WRAP)
        end -= CLASSIC_CLOCK_WRAP;
    return end;
}

uint32_t radio_link_clock(RadioLink *link)
{
    uint32_t clock;
    radio_link_clocks(link, &clock, NULL);
    return clock;
}

uint32_t radio_clock_offset(const RadioLink *link)
{
    return frame_clock_offset(link->frame);
}

int32_t radio_bit_offset(const RadioLink *link)
{
    unsigned flags = link->link_flags;
    int offset = link->frame->bit_offset;
    if (flags & LINK_SLAVE)
        offset += ((link->frame->window >> 1) & 0x7ff) - 16;
    return (int16_t)offset;
}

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
