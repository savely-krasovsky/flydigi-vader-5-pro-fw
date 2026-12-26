#include "bluetooth/le_sleep.h"
#include "bluetooth/radio_sleep.h"
#include "system/fault.h"

enum {
    INTERVAL_LOW = 1,
    MODE = 2,
    EVENT = 3,
    INSTANT = 5,
    HOP = 6,
    LATENCY = 9,
    INTERVAL_HIGH = 15,
};
enum {
    SLEEP_REQUEST = 1,
    RADIO_BUSY = 2,
    CLOCK_RESTORED = 4,
    CLOCK_STOPPED = 8,
    SLEEP_ENABLE = 32,
    WAKE_PENDING = 128,
    CHECK_STATE = 256,
};

static uint16_t le_sleep_event(LeSlot *slot)
{
    return le_anchor_read(slot, EVENT) - 1;
}

static uint16_t le_sleep_instant(LeSlot *slot)
{
    return le_anchor_read(slot, INSTANT);
}

static unsigned le_sleep_latency(LeSlot *slot)
{
    return (le_anchor_read(slot, LATENCY) >> 7) & 511;
}

static bool le_can_skip(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    return radio->latency && radio->latency_state != 1 && le_sleep_latency(slot);
}

static unsigned le_sleep_interval(LeSlot *slot)
{
    unsigned low = le_anchor_read(slot, INTERVAL_LOW) & 0x7fff;
    unsigned high = le_anchor_read(slot, INTERVAL_HIGH) & 255;
    return low | high << 16;
}

/* A pending link update must leave two events for the instant. The
 * event counter wraps at 16 bits independently of the slot clock. */
static unsigned wake_deadline(LeSlot *slot, unsigned clock)
{
    if (!le_can_skip(slot))
        return clock;
    unsigned skip = le_sleep_latency(slot);
    unsigned interval = le_sleep_interval(slot);
    unsigned instant = le_sleep_instant(slot);
    uint16_t remaining = instant - le_sleep_event(slot);
    if (slot->radio->instant_valid && remaining >= 2 && remaining <= skip + 1)
        skip = remaining - 2;
    return clock + interval * skip;
}

static uint32_t le_sleep_timeout(void *context)
{
    enum { WAKE_MARGIN = 4 };
    LeSlot *slot = context;
    unsigned start, deadline, now;
    do {
        if (LE_PORT->status & RADIO_BUSY || le_event_pending())
            return 0;
        if (slot->radio->instant_valid) {
            unsigned event = le_sleep_event(slot);
            if (event + 1 == le_sleep_instant(slot))
                return 0;
        }
        start = le_clock(slot);
        deadline = wake_deadline(slot, start);
        now = le_clock(slot);
    } while (!start && now);
    if (now <= WAKE_MARGIN || LE_PORT->status & RADIO_BUSY || le_event_pending())
        return 0;
    return deadline >= WAKE_MARGIN ? (deadline - WAKE_MARGIN) * BT_SLOT_US : 0;
}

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
    while (!(LE_PORT->status & CLOCK_STOPPED)) {
    }
    while (BT_PHASE & BT_PHASE_BUSY) {
    }
    unsigned slots = (radio_phase_us() + usec) / BT_SLOT_US + 1;
    if (wake_deadline(slot, le_clock(slot)) <= slots) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

static void advance_events(LeSlot *slot, uint16_t skipped)
{
    if (le_can_skip(slot)) {
        unsigned hop = le_anchor_read(slot, HOP);
        unsigned step = (hop >> 8) & 31;
        unsigned channel = ((hop & 63) + step * skipped) % 37;
        le_anchor_write(slot, HOP, (hop & 0xffc0) | channel);
    }

    unsigned latency = le_sleep_latency(slot);
    if (latency < skipped)
        latency += slot->radio->latency_count;
    unsigned mode = le_anchor_read(slot, MODE);
    le_anchor_write(slot, MODE, (mode & 0xfe00) | ((latency - skipped) & 511));
    unsigned control = le_anchor_read(slot, LATENCY);
    le_anchor_write(slot, LATENCY, (control & 0xffbf) | 0x40);
    mode = le_anchor_read(slot, MODE);
    le_anchor_write(slot, MODE, (mode & 0xfe00) | (slot->radio->latency_count & 511));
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
    if (offset > clock)
        offset -= interval;
    LE_PORT->sleep_slots = offset;
    LE_PORT->sleep_slots_high = (int32_t)offset >> 16;
    LE_PORT->sleep_remainder = elapsed % BT_SLOT_US;

    /* The port latches whole slots and the fractional correction
     * separately. A carry at the boundary affects the event count. */
    uint16_t remaining = clock - offset;
    interval = le_sleep_interval(slot);
    unsigned first = ((uint16_t)clock + 1u) * BT_SLOT_US - LE_PORT->bit_count;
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
