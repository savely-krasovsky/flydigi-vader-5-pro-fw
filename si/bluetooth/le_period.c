#include "bluetooth/le_control.h"
#include "bluetooth/le_timing.h"
#include "driver/br23.h"

enum { ANCHOR_VALID = 1 << 15, SLOT_US = 625, LAST_ADV_SLOT = 2047 };
enum {
    CLOCK_LOW = 0,
    PERIOD_LOW = 1,
    INTERVAL = 3,
    OFFSET = 4,
    HOP = 6,
    CLOCK_HIGH = 14,
    PERIOD_HIGH = 15,
};

void le_set_interval(LeSlot *slot, unsigned interval)
{
    LeRadio *radio = slot->radio;
    le_anchor_write(slot, INTERVAL, interval);
    radio->frame.event_count = 0;
}

void le_set_period(LeSlot *slot, int duration, unsigned enable)
{
    /* The anchor port takes a signed slot count, split after division. */
    int period = duration / SLOT_US;
    le_anchor_write(slot, PERIOD_LOW, (uint16_t)period);
    le_anchor_write(slot, PERIOD_HIGH, (enable << 15) | (period >> 16));
}

void le_set_hop(LeSlot *slot, unsigned hop)
{
    le_anchor_write(slot, HOP, hop | ANCHOR_VALID);
}

/* Connection timing is specified in 1.25 ms units, twice a radio slot. */
#define WINDOW_START(p) ((p)->window_offset * 2)
#define NEXT_WINDOW(p)  (WINDOW_START(p) + (p)->interval * 2)

/* Near the end of the advertising clock, pick the first window after
 * rollover. The terminal slot itself wraps the unsigned remaining count.
 * The port reads the connection parameters for each half of the clock. */
void le_schedule_wrap(unsigned clock, unsigned bits, LeSlot *slot, const LeParameters *parameters)
{
    while (bits >= 424) {
        clock = le_clock(slot);
        bits = (uint16_t)LE_PORT->bit_count;
    }
    le_anchor_write(slot, OFFSET, le_anchor_read(slot, OFFSET) & 0x7fff);
    unsigned remaining = LAST_ADV_SLOT - 1 - clock;
    if (WINDOW_START(parameters) <= remaining) {
        le_anchor_write(slot, CLOCK_LOW, NEXT_WINDOW(parameters) - remaining - 1);
        le_anchor_write(slot, CLOCK_HIGH,
                        ((NEXT_WINDOW(parameters) - remaining - 1) >> 16) | ANCHOR_VALID);
        le_set_interval(slot, 1);
        unsigned hop = parameters->hop_and_accuracy & 31;
        le_set_hop(slot, hop << 8 | hop << 1);
    } else {
        le_anchor_write(slot, CLOCK_LOW, WINDOW_START(parameters) - remaining - 1);
        le_anchor_write(slot, CLOCK_HIGH,
                        ((WINDOW_START(parameters) - remaining - 1) >> 16) | ANCHOR_VALID);
    }
}
