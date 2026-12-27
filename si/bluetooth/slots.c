#include "bluetooth/slot_timer.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/exchange.h"
#include "bluetooth/slot_mask.h"
#include "driver/br23.h"
#include "system/assert.h"

enum { SLOT_DISABLED = 1 << 12 };

uint8_t schedule_flags;

CLASSIC_RF_CODE void mask_even_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t slot = classic_exchange.schedule[i];
        classic_exchange.schedule[i] = i & 1 ? slot & ~SLOT_DISABLED : slot | SLOT_DISABLED;
    }
}

CLASSIC_RF_CODE void mask_odd_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t slot = classic_exchange.schedule[i];
        classic_exchange.schedule[i] = i & 1 ? slot | SLOT_DISABLED : slot & ~SLOT_DISABLED;
    }
}

CLASSIC_RF_CODE void unmask_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i)
        classic_exchange.schedule[i] &= ~SLOT_DISABLED;
}

CLASSIC_RF_CODE void radio_schedule_bit(int bit, int set)
{
    if (set) {
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] |= 1u << bit;
    } else {
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] &= ~(1u << bit);
    }
}

CLASSIC_RF_CODE void radio_schedule_enable(int enable)
{
    interrupt_lock();
    if (enable) {
        schedule_flags |= RADIO_ACTIVE;
        if (!(schedule_flags & LE_RESERVED))
            radio_apply_phase();
    } else {
        schedule_flags &= ~RADIO_ACTIVE;
        radio_schedule_bit(12, true);
    }
    interrupt_unlock();
}

void radio_frame_select(RadioFrame *frame, uint8_t phase)
{
    /* The exchange base is a live register. Hardware gets a second
     * sample before an out-of-range frame triggers the assertion.
     * The board policy is constant. Only the selected path resamples. */
    if (RADIO_DMA_OFFSET(frame) >= RADIO_FRAME_LIMIT) {
        if (config_asser && RADIO_DMA_OFFSET(frame) >= RADIO_FRAME_LIMIT)
            cpu_assert_debug();
        else if (!config_asser && RADIO_DMA_OFFSET(frame) >= RADIO_FRAME_LIMIT)
            p33_reset();
    }
    BR23_ASSERT((uintptr_t)frame < (uintptr_t)classic_exchange.rx);

    interrupt_lock();
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t flags = classic_exchange.schedule[i] & ~(RADIO_FRAME_LIMIT - 1);
        classic_exchange.schedule[i] = flags | RADIO_DMA_OFFSET(frame);
    }
    classic_exchange.phase = phase;
    classic_exchange.current = frame;
    radio_schedule_enable(true);
    interrupt_unlock();
}

CLASSIC_RF_CODE void radio_frame_suspend(RadioFrame *frame)
{
    if ((classic_exchange.schedule[0] & (RADIO_FRAME_LIMIT - 1)) == RADIO_DMA_OFFSET(frame))
        radio_schedule_enable(false);
}

CLASSIC_RF_CODE uint32_t classic_clock(void)
{
    return classic_latch_clock();
}

CLASSIC_RF_CODE uint8_t radio_hop_index(RadioFrame *frame)
{
    unsigned mask = 1u << (frame - classic_exchange.frames);
    for (int i = 0; i < RADIO_FRAMES; ++i) {
        if (classic_exchange.hopping[i] == mask)
            return i;
    }
    return UINT8_MAX;
}

CLASSIC_RF_CODE void radio_frame_release(RadioFrame *frame)
{
    radio_frame_suspend(frame);
    interrupt_lock();
    bool active = classic_exchange.current == frame;
    unsigned index = frame - classic_exchange.frames;
    interrupt_unlock();
    if (active) {
        uint32_t deadline = classic_clock() + 3;
        while (!classic_clock_ahead(classic_clock(), deadline)) {
        }
    }
    classic_exchange.allocated &= ~(1u << index);
    uint8_t hop = radio_hop_index(frame);
    if (hop != UINT8_MAX)
        classic_exchange.hopping[hop] = 0;
}

CLASSIC_RF_CODE void radio_rx_pointer(RadioFrame *frame, unsigned bank, const void *buffer)
{
    frame->rx_pointer[bank] = buffer ? RADIO_DMA_OFFSET(buffer) : 0x8000;
}

CLASSIC_RF_CODE unsigned radio_allocate_address(void)
{
    for (int address = 1; address <= 7; ++address) {
        if (!(baseband.addresses & (1 << address))) {
            baseband.addresses |= 1 << address;
            return address;
        }
    }
    /* The controller increments the entire mask on exhaustion. */
    return baseband.addresses++;
}

CLASSIC_RF_CODE void slot_timer_release(uint8_t index)
{
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control &= ~(1u << index);
    BT_SLOT_TIMERS->deadline[index].clock = 0;
    baseband.timers_used &= ~(1u << index);
}

CLASSIC_RF_CODE void slot_timer_schedule(uint8_t index, SlotCallback callback, void *context,
                                         uint32_t delay, uint32_t start)
{
    baseband.timers[index].context = context;
    baseband.timers[index].handler = callback;
    BT_SLOT_TIMERS->deadline[index].clock = start + delay;
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control |= 1u << index;
}

CLASSIC_RF_CODE void slot_timer_set(uint8_t index, SlotCallback callback, void *context,
                                    uint32_t delay)
{
    slot_timer_schedule(index, callback, context, delay, classic_clock());
}

CLASSIC_RF_CODE void slot_timer_reset(uint8_t index, uint32_t delay)
{
    BT_SLOT_TIMERS->deadline[index].clock = classic_clock() + delay;
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control |= 1u << index;
}

CLASSIC_RF_CODE uint8_t slot_timer_allocate(void)
{
    for (int index = 0; index < CLASSIC_TIMERS; ++index) {
        if (!(baseband.timers_used & (1 << index))) {
            baseband.timers_used |= 1 << index;
            return index;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}
