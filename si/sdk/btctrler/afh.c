#include "sdk/btctrler/afh.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/sniff.h"
#include "driver/br23.h"
#include "kernel/assert.h"
#include <string.h>

enum { SLOT_PAIR_MASK = 2 * CLASSIC_CLOCK_WRAP - 2 };

enum { AFH_BYTES = 10, HALF_MAP = AFH_BYTES / 2 };
_Static_assert(sizeof(((RadioLink *)0)->channel_map) == AFH_BYTES &&
                   sizeof classic_exchange.frequencies[0] == AFH_BYTES * 8,
               "Adaptive hopping map and channel table");

/* Split each mask byte between the even and odd halves. Two consecutive
 * bytes contribute a nibble each to both halves of the remapping bitmap. */
void afh_fill_channels(uint8_t *channels, const uint8_t *map)
{
    int byte, bit;
    uint8_t ordered[AFH_BYTES];
    memset(ordered, 0, sizeof ordered);
    for (byte = 0; byte < AFH_BYTES; ++byte) {
        uint8_t bits = map[byte];
        for (bit = 0; bit < 8; ++bit) {
            unsigned enabled = bits & (1u << bit);
            int parity = bit % 2;
            enabled >>= (bit >> 1) + parity;
            if (byte & 1)
                enabled <<= 4;
            if (parity)
                ordered[(byte >> 1) + HALF_MAP] |= enabled;
            else
                ordered[byte >> 1] |= enabled;
        }
    }

    memset(channels, 0, sizeof classic_exchange.frequencies[0]);
    uint8_t channel = 0;
    for (byte = 0; byte < AFH_BYTES; ++byte) {
        for (bit = 0; bit < 8; ++bit) {
            if (ordered[byte] & (1u << bit))
                *channels++ = channel;
            channel += 2;
        }
        if (byte == HALF_MAP - 1)
            channel = 1;
    }
}

void afh_apply(RadioFrame *frame, const uint8_t *map)
{
    int byte, bit, count = 0;
    uint8_t index = radio_hop_index(frame);
    if (index == UINT8_MAX) {
        int owner = frame - classic_exchange.frames;
        int free_bank;
        for (free_bank = 0; free_bank < RADIO_FRAMES; ++free_bank) {
            if (!classic_exchange.hopping[free_bank]) {
                classic_exchange.hopping[free_bank] = 1u << owner;
                break;
            }
        }
        BR23_ASSERT(free_bank < RADIO_FRAMES);
        index = free_bank;
    }
    /* Table 0 has all the channels. */
    uint8_t bank = index + 1;
    afh_fill_channels(classic_exchange.frequencies[bank], map);

    /* The hardware also takes the bitmap itself, with its
     * population in the top byte of the last register. */
    uint32_t low = (uint32_t)map[3] << 24 | map[2] << 16 | map[1] << 8 | map[0];
    uint32_t middle = (uint32_t)map[7] << 24 | map[6] << 16 | map[5] << 8 | map[4];
    uint32_t high = map[9] << 8 | map[8];
    for (byte = 0; byte < AFH_BYTES; ++byte)
        for (bit = 0; bit < 8; ++bit)
            if (map[byte] & (1u << bit))
                ++count;

    high |= count << 24;
    AfhBank *registers = &BT_AFH[index];
    registers->low = low;
    registers->middle = middle;
    registers->high = high;
    frame->mode = (frame->mode & ~FRAME_TABLE_MASK) | bank << FRAME_TABLE_SHIFT;
    frame->format |= FRAME_AFH;
}

/* Program the change one pair of slots early. Compare instants
 * modulo the 27-bit clock and round the delay to a slot pair. */
static uint32_t change_delay(RadioLink *link, uint32_t instant)
{
    enum { SLOT_PAIR = 2 };
    uint32_t adjusted = instant + afh_sniff_delay(link, instant) + CLASSIC_CLOCK_WRAP - SLOT_PAIR;
    uint32_t target = adjusted & (CLASSIC_CLOCK_WRAP - 1);
    uint32_t now = radio_link_clock(link);
    if (now > target) {
        if (((now - target) & SLOT_PAIR_MASK) <= CLASSIC_CLOCK_HORIZON)
            return SLOT_PAIR;
        target = adjusted | CLASSIC_CLOCK_WRAP;
    }
    uint32_t delay = (target - now) & SLOT_PAIR_MASK;
    return delay < SLOT_PAIR ? SLOT_PAIR : delay;
}

void afh_schedule(RadioLink *link, uint32_t instant, uint8_t enabled, const uint8_t *map)
{
    RadioFrame *frame = link->frame;
    if (!enabled) {
        /* The table number has a second bit, which the factory leaves set. */
        frame->mode &= ~(1u << FRAME_TABLE_SHIFT);
        frame->format &= ~FRAME_AFH;
        return;
    }

    memcpy(link->channel_map, map, sizeof link->channel_map);
    uint32_t delay = change_delay(link, instant);
    if (delay > CLASSIC_CLOCK_HORIZON) {
        afh_apply(frame, link->channel_map);
        return;
    }
    if (link->afh_timer == UINT8_MAX)
        link->afh_timer = slot_timer_allocate();
    slot_timer_set(link->afh_timer, afh_timeout, link, delay);
}

void afh_timeout(void *context)
{
    RadioLink *link = context;
    interrupt_lock();
    if (link->afh_timer != UINT8_MAX) {
        slot_timer_release(link->afh_timer);
        link->afh_timer = UINT8_MAX;
    }
    interrupt_unlock();
    afh_apply(link->frame, link->channel_map);
}

unsigned afh_sniff_delay(RadioLink *link, uint32_t instant)
{
    LmpConnection *connection = lmp_find(link);
    if (lmp_has_esco() || !connection || connection->mode != MODE_SNIFF || !connection->sniff)
        return 0;
    const SniffConnection *sniff = connection->sniff;
    instant = classic_anchor_clock(instant, sniff->timing);
    int interval = sniff->interval;
    int offset = interval - (int)(instant % interval) + sniff->offset + 2 * sniff->attempts;
    return offset % interval;
}
