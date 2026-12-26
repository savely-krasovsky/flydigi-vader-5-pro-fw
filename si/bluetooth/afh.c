#include "bluetooth/afh.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/sniff.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

enum { AFH_ENABLE = 64, CLOCK_WRAP = 1 << 27, CLOCK_LIMIT = 0x41eb000 };

static unsigned allocate(RadioFrame *frame)
{
    unsigned index = radio_hop_index(frame);
    if (index != UINT8_MAX)
        return index;
    for (index = 0; index < RADIO_FRAMES; index++) {
        if (!classic_exchange.hopping[index]) {
            classic_exchange.hopping[index] = 1u << (frame - classic_exchange.frames);
            return index;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}

void afh_apply(RadioFrame *frame, const uint8_t *map)
{
    unsigned index = allocate(frame);
    unsigned bank = index + 1;
    uint8_t *channels = classic_exchange.frequencies[bank];
    memset(channels, 0, sizeof classic_exchange.frequencies[bank]);
    /* The BR/EDR remapping table lists enabled even channels first,
     * then all the odd ones. The hardware mask stays in channel order. */
    unsigned count = 0;
    for (unsigned parity = 0; parity < 2; parity++)
        for (unsigned i = parity; i < 80; i += 2)
            if (map[i / 8] & (1u << (i % 8)))
                channels[count++] = i;

    AfhBank *registers = &BT_AFH[index];
    registers->low = map[0] | map[1] << 8 | map[2] << 16 | (uint32_t)map[3] << 24;
    registers->middle = map[4] | map[5] << 8 | map[6] << 16 | (uint32_t)map[7] << 24;
    registers->high = map[8] | map[9] << 8 | count << 24;
    frame->mode = (frame->mode & 63) | bank << 6;
    frame->format |= AFH_ENABLE;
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
    if (lmp_has_esco() || !connection || connection->mode != 2 || !connection->sniff)
        return 0;
    const SniffConnection *sniff = connection->sniff;
    if (sniff->timing & 2)
        instant ^= 1u << 26;
    unsigned interval = sniff->interval;
    return (interval - instant % interval + sniff->offset + 2 * sniff->attempts) % interval;
}

void afh_schedule(RadioLink *link, uint32_t instant, uint8_t enabled, const uint8_t *map)
{
    RadioFrame *frame = link->frame;
    if (!enabled) {
        frame->mode &= ~AFH_ENABLE;
        frame->format &= ~AFH_ENABLE;
        return;
    }

    memcpy(link->channel_map, map, sizeof link->channel_map);
    uint32_t target = (instant + afh_sniff_delay(link, instant) - 2) & (CLOCK_WRAP - 1);
    uint32_t now = radio_link_clock(link);
    uint32_t delay = 2;
    if (now <= target || ((now - target) & ~1u) > CLOCK_LIMIT) {
        if (now > target)
            target += CLOCK_WRAP;
        delay = (target - now) & ~1u;
        if (delay < 2)
            delay = 2;
        if (delay > CLOCK_LIMIT) {
            afh_apply(frame, link->channel_map);
            return;
        }
    }
    if (link->afh_timer == UINT8_MAX)
        link->afh_timer = slot_timer_allocate();
    slot_timer_set(link->afh_timer, afh_timeout, link, delay);
}
