#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"
#include "system/timer.h"
#include "driver/br23.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/radio_config.h"

enum { CLOCK_WRAP = 1 << 27, CLOCK_LIMIT = 0x41eb000 };

uint32_t classic_bit_clock(void)
{
    return BT_BIT_CLOCK;
}

bool classic_clock_ahead(uint32_t target, uint32_t now)
{
    if ((int32_t)target <= (int32_t)now)
        target += CLOCK_WRAP;
    return (int32_t)(target - now) < CLOCK_LIMIT;
}

int32_t classic_clock_elapsed(uint32_t start, uint32_t now)
{
    /* The wrapped path retains the half-slot bit. */
    if ((int32_t)now >= (int32_t)start)
        return (now - start) & 0x0ffffffe;
    return CLOCK_WRAP - start + now;
}

void slot_timer_disable(uint8_t index)
{
    BT_SLOT_TIMERS->control &= ~(1u << index);
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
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
        if (!link->frame || !link->supervision_timeout)
            continue;
        int32_t elapsed = classic_clock_elapsed(link->supervision_start, now);
        if (elapsed >= BOOST_DELAY)
            radio_set_power(link, false, RADIO_LEVELS - 1);
        if (link->mode_flags & SNIFF)
            elapsed -= SNIFF_GRACE;
        if (elapsed >= link->supervision_timeout) {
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
        slot_timer_fire(i);
    }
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
    if ((int32_t)end >= CLOCK_WRAP)
        end -= CLOCK_WRAP;
    return end;
}

void radio_link_clocks(RadioLink *link, uint32_t *adjusted, uint32_t *native)
{
    uint32_t now = classic_clock();
    uint32_t sum = now + radio_clock_offset(link);
    /* A signed offset can carry into either neighboring clock epoch. */
    if ((int32_t)sum < 0)
        sum += CLOCK_WRAP;
    else if ((int32_t)sum >= CLOCK_WRAP)
        sum -= CLOCK_WRAP;
    if (adjusted)
        *adjusted = sum;
    if (native)
        *native = now;
}

uint32_t radio_link_clock(RadioLink *link)
{
    uint32_t clock;
    radio_link_clocks(link, &clock, NULL);
    return clock;
}

uint32_t radio_clock_offset(const RadioLink *link)
{
    uint32_t offset = (uint32_t)link->frame->clock_offset_high << 16;
    return offset | link->frame->clock_offset_low;
}

int16_t radio_bit_offset(const RadioLink *link)
{
    enum { SLAVE = 1 << 3 };
    unsigned flags = link->link_flags;
    int offset = link->frame->bit_offset;
    if (flags & SLAVE)
        offset += ((link->frame->window >> 1) & 0x7ff) - 16;
    return offset;
}

uint32_t radio_native_clock(void)
{
    return classic_clock();
}
