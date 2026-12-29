#include "btctrler/le_sleep.h"
#include "btctrler/le_deadline.h"
#include "btctrler/radio_sleep.h"
#include "kernel/assert.h"
#include "include_lib/driver/cpu/br23/asm/power_interface.h"

static void le_sleep_prepare(void *context)
{
    (void)context;
    LE_PORT->status &= ~LE_CLOCK_RESTORED;
    LE_PORT->status |= LE_SLEEP_ENABLE;
    LE_PORT->status |= LE_SLEEP_REQUEST;
    BR23_ASSERT(!(LE_PORT->status & LE_CHECK_STATE) || (LE_PORT->status & ~0x3ffu) == 0x1800);
}

static void le_sleep_suspend(void *context, uint32_t usec)
{
    LeSlot *slot = context;
    LeRadio *radio = slot->radio;
    while (!(LE_PORT->status & LE_CLOCK_STOPPED)) {
    }
    while (BT_PHASE & BT_PHASE_BUSY) {
    }
    unsigned slots = (radio_phase_us() + usec) / BT_SLOT_US + 1;
    /* Resample at suspension. The countdown may have changed since
     * the power manager last queried the timeout. */
    unsigned clock = le_clock(slot);
    unsigned deadline = le_wake_deadline(slot, radio, clock);
    BR23_ASSERT(deadline > slots);
}

static void advance_events(LeSlot *slot, uint16_t skipped)
{
    enum { CHANNEL_BITS = 63 };
    if (le_can_skip(slot)) {
        unsigned hop = le_anchor_read(slot, ANCHOR_HOP);
        unsigned step = (hop >> ANCHOR_HOP_SHIFT) & ANCHOR_HOP_BITS;
        unsigned channel = ((hop & CHANNEL_BITS) + step * skipped) % LE_DATA_CHANNELS;
        le_anchor_write(slot, ANCHOR_HOP, (hop & (uint16_t)~CHANNEL_BITS) | channel);
    }

    /* First latch the unconsumed latency. After the latch pulse,
     * restore the configured count for subsequent events. */
    LeRadio *radio = slot->radio;
    unsigned latency = (uint16_t)le_anchor_read(slot, ANCHOR_LATENCY) >> ANCHOR_LATENCY_SHIFT;
    if (latency < skipped)
        latency += radio->latency_count;
    latency -= skipped;
    unsigned mode = le_anchor_read(slot, ANCHOR_MODE);
    le_anchor_write(slot, ANCHOR_MODE,
                    (mode & (uint16_t)~ANCHOR_LATENCY_COUNT) | (latency & ANCHOR_LATENCY_COUNT));
    unsigned control = le_anchor_read(slot, ANCHOR_LATENCY);
    le_anchor_write(slot, ANCHOR_LATENCY,
                    (control & (uint16_t)~ANCHOR_LATCH_LATENCY) | ANCHOR_LATCH_LATENCY);
    uint16_t configured = le_anchor_read(slot, ANCHOR_MODE);
    configured =
        (configured & ~ANCHOR_LATENCY_COUNT) | (radio->latency_count & ANCHOR_LATENCY_COUNT);
    le_anchor_write(slot, ANCHOR_MODE, configured);
    uint16_t event = le_anchor_read(slot, ANCHOR_EVENT);
    le_anchor_write(slot, ANCHOR_EVENT, event + skipped);
}

static void le_sleep_resume(void *context, uint32_t usec)
{
    LeSlot *slot = context;
    unsigned elapsed = radio_elapsed(usec);
    unsigned clock = le_clock(slot);
    BR23_ASSERT(clock);
    unsigned interval = le_sleep_interval(slot);
    unsigned offset = elapsed / BT_SLOT_US % interval + 1;
    if (clock < offset)
        offset -= interval;
    LE_PORT->sleep_slots = offset;
    LE_PORT->sleep_slots_high = (int32_t)offset >> 16;
    LE_PORT->sleep_remainder = elapsed % BT_SLOT_US;

    /* The port latches whole slots and the fractional correction
     * separately. A carry at the boundary affects the event count. */
    uint16_t remaining = clock - offset;
    interval = le_sleep_interval(slot);
    unsigned first = (uint16_t)clock * BT_SLOT_US + (BT_SLOT_US - LE_PORT->bit_count);
    unsigned skipped = 0;
    if (remaining == interval - 1) {
        unsigned bits = LE_PORT->bit_count;
        if (bits + LE_PORT->sleep_remainder < BT_SLOT_US)
            skipped = 1;
    }
    if (elapsed >= first)
        skipped += (elapsed - first) / BT_SLOT_US / interval + 1;
    advance_events(slot, skipped);
    LE_PORT->status |= LE_CLOCK_RESTORED;
}

static void le_sleep_finish(void *context, uint32_t usec)
{
    (void)usec;
    while (LE_PORT->status & LE_CLOCK_STOPPED) {
    }
    le_clock(context);
    if (LE_PORT->status & LE_WAKE_PENDING)
        BT_WAKE_CONTROL |= 2;
}

static const char le_sleep_name[] = "ble";
static const PowerOps le_power_ops = {
    .name = le_sleep_name,
    .get_timeout = le_sleep_timeout,
    .suspend_probe = le_sleep_prepare,
    .suspend_post = le_sleep_suspend,
    .resume = le_sleep_resume,
    .resume_post = le_sleep_finish,
};

void le_register_power(LeSlot *slot)
{
    slot->power_control = radio_power_register(slot, &le_power_ops);
    BR23_ASSERT(slot->power_control);
}
