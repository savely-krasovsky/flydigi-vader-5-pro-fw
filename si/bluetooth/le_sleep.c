#include "bluetooth/le_sleep.h"
#include "bluetooth/le_deadline.h"
#include "bluetooth/radio_sleep.h"
#include "kernel/fault.h"

enum {
    SLEEP_REQUEST = 1,
    CLOCK_RESTORED = 4,
    CLOCK_STOPPED = 8,
    SLEEP_ENABLE = 32,
    WAKE_PENDING = 128,
    CHECK_STATE = 256,
};

static void le_sleep_prepare(void *context)
{
    (void)context;
    LE_PORT->status &= ~CLOCK_RESTORED;
    LE_PORT->status |= SLEEP_ENABLE;
    LE_PORT->status |= SLEEP_REQUEST;
    if ((LE_PORT->status & CHECK_STATE) && (LE_PORT->status & ~0x3ffu) != 0x1800) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

static void le_sleep_suspend(void *context, uint32_t usec)
{
    LeSlot *slot = context;
    LeRadio *radio = slot->radio;
    while (!(LE_PORT->status & CLOCK_STOPPED)) {
    }
    while (BT_PHASE & BT_PHASE_BUSY) {
    }
    unsigned slots = (radio_phase_us() + usec) / BT_SLOT_US + 1;
    /* Resample at suspension. The countdown may have changed since
     * the power manager last queried the timeout. */
    unsigned clock = le_clock(slot);
    unsigned deadline = le_wake_deadline(slot, radio, clock);
    if (deadline <= slots) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

static inline uint16_t read_mode(LeSlot *slot)
{
    return le_anchor_read(slot, MODE);
}

static void advance_events(LeSlot *slot, uint16_t skipped)
{
    if (le_can_skip(slot)) {
        unsigned hop = le_anchor_read(slot, HOP);
        unsigned step = (hop >> 8) & 31;
        unsigned channel = ((hop & 63) + step * skipped) % 37;
        le_anchor_write(slot, HOP, (hop & 0xffc0) | channel);
    }

    /* First latch the unconsumed latency. After the latch pulse,
     * restore the configured count for subsequent events. */
    LeRadio *radio = slot->radio;
    unsigned latency = (uint16_t)le_anchor_read(slot, LATENCY) >> 7;
    if (latency < skipped)
        latency += radio->latency_count;
    latency -= skipped;
    unsigned mode = le_anchor_read(slot, MODE);
    le_anchor_write(slot, MODE, (mode & 0xfe00) | (latency & 511));
    unsigned control = le_anchor_read(slot, LATENCY);
    le_anchor_write(slot, LATENCY, (control & 0xffbf) | 0x40);
    uint16_t configured = read_mode(slot);
    configured = (configured & ~511) | (radio->latency_count & 511);
    le_anchor_write(slot, MODE, configured);
    uint16_t event = le_anchor_read(slot, EVENT);
    le_anchor_write(slot, EVENT, event + skipped);
}

static void le_sleep_resume(void *context, uint32_t usec)
{
    LeSlot *slot = context;
    unsigned elapsed = radio_elapsed(usec);
    unsigned clock = le_clock(slot);
    if (!clock) {
        cpu_assert_debug();
        for (;;) {
        }
    }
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
    LE_PORT->status |= CLOCK_RESTORED;
}

static void le_sleep_finish(void *context, uint32_t usec)
{
    (void)usec;
    while (LE_PORT->status & CLOCK_STOPPED) {
    }
    le_clock(context);
    if (LE_PORT->status & WAKE_PENDING)
        BT_WAKE_CONTROL |= 2;
}

static const char le_sleep_name[] = "ble";
static const PowerOps le_power_ops = {
    .name = le_sleep_name,
    .timeout = le_sleep_timeout,
    .prepare = le_sleep_prepare,
    .suspend = le_sleep_suspend,
    .resume = le_sleep_resume,
    .finish = le_sleep_finish,
};

void le_register_power(LeSlot *slot)
{
    slot->power_control = radio_power_register(slot, &le_power_ops);
    if (!slot->power_control) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}
