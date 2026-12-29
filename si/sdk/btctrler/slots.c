#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/slot_mask.h"
#include "sdk/btctrler/slot_timer.h"
#include "driver/br23.h"
#include "kernel/assert.h"

/* The hardware may still use a frame for this long after it is suspended. */
enum { RELEASE_SLOTS = 3 };

/* rx_pointer without a buffer */
enum { RX_NO_BUFFER = 0x8000 };

uint8_t schedule_flags;

void mask_even_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t slot = classic_exchange.schedule[i];
        classic_exchange.schedule[i] = i & 1 ? slot & ~SLOT_DISABLED : slot | SLOT_DISABLED;
    }
}

void mask_odd_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t slot = classic_exchange.schedule[i];
        classic_exchange.schedule[i] = i & 1 ? slot | SLOT_DISABLED : slot & ~SLOT_DISABLED;
    }
}

void unmask_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i)
        classic_exchange.schedule[i] &= ~SLOT_DISABLED;
}

void radio_schedule_bit(int bit, int set)
{
    if (set) {
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] |= 1u << bit;
    } else {
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] &= ~(1u << bit);
    }
}

void radio_schedule_enable(int enable)
{
    interrupt_lock();
    if (enable) {
        schedule_flags |= RADIO_ACTIVE;
        if (!(schedule_flags & LE_RESERVED))
            radio_apply_phase();
    } else {
        schedule_flags &= ~RADIO_ACTIVE;
        radio_schedule_bit(SLOT_DISABLED_BIT, true);
    }
    interrupt_unlock();
}

void radio_frame_select(RadioFrame *frame, uint8_t phase)
{
    /* The exchange base is a live register. Hardware gets a second
     * sample before an out-of-range frame triggers the assertion. */
    if (RADIO_DMA_OFFSET(frame) >= RADIO_FRAME_LIMIT)
        BR23_ASSERT(RADIO_DMA_OFFSET(frame) < RADIO_FRAME_LIMIT);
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

void radio_frame_suspend(RadioFrame *frame)
{
    if ((classic_exchange.schedule[0] & (RADIO_FRAME_LIMIT - 1)) == RADIO_DMA_OFFSET(frame))
        radio_schedule_enable(false);
}

uint32_t classic_clock(void)
{
    return classic_latch_clock();
}

uint8_t radio_hop_index(RadioFrame *frame)
{
    unsigned mask = 1u << (frame - classic_exchange.frames);
    for (int i = 0; i < RADIO_FRAMES; ++i) {
        if (classic_exchange.hopping[i] == mask)
            return i;
    }
    return UINT8_MAX;
}

void radio_frame_release(RadioFrame *frame)
{
    radio_frame_suspend(frame);
    interrupt_lock();
    bool active = classic_exchange.current == frame;
    unsigned index = frame - classic_exchange.frames;
    interrupt_unlock();
    if (active) {
        uint32_t deadline = classic_clock() + RELEASE_SLOTS;
        while (!classic_clock_ahead(classic_clock(), deadline)) {
        }
    }
    classic_exchange.allocated &= ~(1u << index);
    uint8_t hop = radio_hop_index(frame);
    if (hop != UINT8_MAX)
        classic_exchange.hopping[hop] = 0;
}

void radio_rx_pointer(RadioFrame *frame, unsigned bank, const void *buffer)
{
    frame->rx_pointer[bank] = buffer ? RADIO_DMA_OFFSET(buffer) : RX_NO_BUFFER;
}

unsigned radio_allocate_address(void)
{
    for (int address = 1; address <= LAST_LT_ADDRESS; ++address) {
        if (!(baseband.addresses & (1 << address))) {
            baseband.addresses |= 1 << address;
            return address;
        }
    }
    /* The controller increments the entire mask on exhaustion. */
    return baseband.addresses++;
}

void slot_timer_release(uint8_t index)
{
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control &= ~(1u << index);
    BT_SLOT_TIMERS->deadline[index].clock = 0;
    baseband.timers_used &= ~(1u << index);
}

void slot_timer_schedule(uint8_t index, SlotCallback callback, void *context, uint32_t delay,
                         uint32_t start)
{
    baseband.timers[index].context = context;
    baseband.timers[index].handler = callback;
    BT_SLOT_TIMERS->deadline[index].clock = start + delay;
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control |= 1u << index;
}

void slot_timer_set(uint8_t index, SlotCallback callback, void *context, uint32_t delay)
{
    slot_timer_schedule(index, callback, context, delay, classic_clock());
}

void slot_timer_reset(uint8_t index, uint32_t delay)
{
    BT_SLOT_TIMERS->deadline[index].clock = classic_clock() + delay;
    BT_SLOT_TIMERS->control |= 1u << (index + TIMER_ACK);
    BT_SLOT_TIMERS->control |= 1u << index;
}

uint8_t slot_timer_allocate(void)
{
    for (int index = 0; index < CLASSIC_TIMERS; ++index) {
        if (!(baseband.timers_used & (1 << index))) {
            baseband.timers_used |= 1 << index;
            return index;
        }
    }
    cpu_assert_debug();
}
