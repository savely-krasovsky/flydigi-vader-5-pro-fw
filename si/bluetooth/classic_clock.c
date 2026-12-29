#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_frame.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/slots.h"
#include "driver/br23.h"
#include "kernel/task_timer.h"

/* The clock in whole pairs of slots, without the low bit that tells them apart. */
enum { ELAPSED_MASK = 0x0ffffffe };

/* A slave opens its receive window this much earlier than half of its width. */
enum { WINDOW_LEAD_US = 16 };

/* After 0.6 s of silence the link transmits at full power. In sniff mode it
 * may stay silent for longer than the supervision timeout. */
enum { BOOST_DELAY_SLOTS = 1000, SNIFF_GRACE_SLOTS = 6400 };

uint32_t classic_bit_clock(void)
{
    return BT_BIT_CLOCK;
}

/* At equal timestamps the controller counts a full clock revolution. */
bool classic_clock_ahead(uint32_t target, uint32_t now)
{
    if ((int32_t)target <= (int32_t)now)
        target += CLASSIC_CLOCK_WRAP;
    return (int32_t)(target - now) < CLASSIC_CLOCK_HORIZON;
}

int32_t classic_clock_elapsed(uint32_t start, uint32_t now)
{
    /* Only the path without a wrap clears the low bit. */
    if ((int32_t)now >= (int32_t)start)
        return (int32_t)((now - start) & ELAPSED_MASK);
    return (int32_t)(CLASSIC_CLOCK_WRAP - start + now);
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

__attribute__((section(".ram_code.radio"))) uint32_t radio_clock_offset(const RadioLink *link)
{
    return frame_clock_offset(link->frame);
}

__attribute__((section(".ram_code.radio"))) int32_t radio_bit_offset(const RadioLink *link)
{
    unsigned flags = link->link_flags;
    int offset = link->frame->bit_offset;
    if (flags & LINK_SLAVE)
        offset += (int)frame_half_window(link->frame) - WINDOW_LEAD_US;
    return (int16_t)offset;
}

void classic_cancel_sleep(void)
{
    baseband.power.deadline = 0;
    radio_rearm_sleep();
}

static void supervise(uint32_t now)
{
    FOR_EACH_RADIO_LINK(link)
    {
        if (!link->frame)
            continue;
        uint16_t timeout = link->supervision_timeout;
        if (!timeout)
            continue;
        int32_t elapsed = classic_clock_elapsed(link->supervision_start, now);
        if (elapsed >= BOOST_DELAY_SLOTS) {
            radio_set_power(link, false, RADIO_LEVELS - 1);
            timeout = link->supervision_timeout;
        }
        if (link->mode_flags & MODE_SLEEPING)
            elapsed -= SNIFF_GRACE_SLOTS;
        if (timeout <= elapsed) {
            classic_cancel_sleep();
            if (!controller_post_link(link, 1, LINK_TIMEOUT))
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

uint32_t radio_native_clock(void)
{
    return classic_clock();
}

void radio_link_clocks(RadioLink *link, uint32_t *adjusted, uint32_t *native)
{
    uint32_t now = classic_clock();
    uint32_t sum = now + frame_clock_offset(link->frame);
    /* A signed offset can carry into either neighboring clock epoch. */
    if ((int32_t)sum < 0)
        sum += CLASSIC_CLOCK_WRAP;
    else if ((int32_t)sum >= CLASSIC_CLOCK_WRAP)
        sum -= CLASSIC_CLOCK_WRAP;
    if (adjusted)
        *adjusted = sum;
    if (native)
        *native = now;
}

/* A slot boundary changes the parity of the local piconet. */
unsigned radio_slot_offset(const RadioLink *link)
{
    uint32_t clock = frame_clock_offset(link->frame);
    int16_t offset = (int16_t)radio_bit_offset(link);
    if (clock & 1) {
        if (offset <= BT_SLOT_US)
            return BT_SLOT_US - offset;
        return 2 * BT_SLOT_US - offset % BT_SLOT_US;
    }
    if (offset <= BT_SLOT_US)
        return 2 * BT_SLOT_US - offset;
    return BT_SLOT_US - offset % BT_SLOT_US;
}
