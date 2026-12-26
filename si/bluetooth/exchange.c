#include "bluetooth/exchange.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/slot_mask.h"
#include "bluetooth/radio_config.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

enum { FRAME_LIMIT = 0x800, RADIO_ACTIVE = 1, LE_RESERVED = 2 };

ClassicExchange classic_exchange;
static uint8_t schedule_flags;
uint8_t coexistence_timer;

void radio_gain(RadioFrame *frame, bool automatic, int gain)
{
    enum { LOW = 800, HIGH = 1100, MAX_GAIN = 15 };
    int8_t level = frame->primary.rx_gain;
    if (automatic) {
        if (frame->primary.rssi[1] < LOW)
            ++level;
        else if (frame->primary.rssi[1] > HIGH)
            --level;
    } else {
        level = gain;
    }
    frame->primary.rx_gain = level < 0 ? 0 : level >= MAX_GAIN ? MAX_GAIN : level;
}

void radio_frame_calibrate(RadioFrame *frame)
{
    int32_t scaled = (0u - (uint16_t)radio_config.oscillator_offset) << 20;
    frame->primary.pll = scaled / 24000;
}

void radio_frame_edr(RadioFrame *frame, bool enable)
{
    if (enable)
        frame->mode |= 8;
    else
        frame->mode &= ~8u;
}

void radio_frame_key(RadioFrame *frame, const uint8_t *key)
{
    for (unsigned i = 0; i < 8; ++i)
        frame->key[i] = key[2 * i] | (key[2 * i + 1] << 8);
}

void radio_frame_encryption(RadioFrame *frame, uint8_t rx, uint8_t tx)
{
    enum { RX_ENABLE = 1 << 15, TX_ENABLE = 1 << 7 };
    frame->link_control[0] &= ~(TX_ENABLE | RX_ENABLE);
    frame->link_control[1] &= ~(TX_ENABLE | RX_ENABLE);
    unsigned mode = (rx << 15) | (tx << 7);
    frame->link_control[0] |= mode;
    frame->link_control[1] |= mode;
}

bool radio_multiple_links(void)
{
    enum { DETACHED = 4 };
    uint8_t count = 0;
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *link = (RadioLink *)item;
        if (link->frame && !(link->link_flags & DETACHED))
            ++count;
    }
    return count > 1;
}

RadioFrame *radio_frame_alloc(void)
{
    interrupt_lock();
    for (int i = 0; i < RADIO_FRAMES; ++i) {
        if (classic_exchange.allocated & (1 << i))
            continue;
        classic_exchange.allocated |= 1 << i;
        RadioFrame *frame = &classic_exchange.frames[i];
        classic_exchange.last_clock[i] = 0;
        memset(frame, 0, sizeof *frame);
        frame->link_control[0] = frame->link_control[1] = 0x4010;
        frame->esco_rx_status[0] = frame->esco_rx_status[1] = 0x83;
        frame->rx_limit = 1021;
        frame->tx_header[0] = frame->tx_header[1] = 0x6007;
        frame->acl_priority = 0x1414;
        frame->esco_priority = 0x1d1d;
        frame->buffer_control = 0x206c;
        radio_frame_calibrate(frame);
        radio_gain(frame, false, 15);
        radio_frame_power(frame, 15);
        interrupt_unlock();
        return frame;
    }
    interrupt_unlock();
    return NULL;
}

static inline void apply_phase(void)
{
    switch (classic_exchange.phase) {
        case 0:
            mask_odd_slots();
            break;
        case 1:
            mask_even_slots();
            break;
        default:
            unmask_slots();
            break;
    }
}

void radio_schedule_enable(bool enable)
{
    interrupt_lock();
    if (enable) {
        schedule_flags |= RADIO_ACTIVE;
        if (!(schedule_flags & LE_RESERVED))
            apply_phase();
    } else {
        schedule_flags &= ~RADIO_ACTIVE;
        radio_schedule_bit(12, true);
    }
    interrupt_unlock();
}

void radio_frame_suspend(RadioFrame *frame)
{
    if ((classic_exchange.schedule[0] & (FRAME_LIMIT - 1)) == (uintptr_t)frame - BT_EXCHANGE_BASE)
        radio_schedule_enable(false);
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
        uint32_t deadline = classic_clock() + 3;
        while (!classic_clock_ahead(classic_clock(), deadline)) {
        }
    }
    classic_exchange.allocated &= ~(1u << index);
    uint8_t hop = radio_hop_index(frame);
    if (hop != UINT8_MAX)
        classic_exchange.hopping[hop] = 0;
}

void radio_frame_select(RadioFrame *frame, uint8_t phase)
{
    /* The exchange base is a live register. Hardware gets a second
     * sample before an out-of-range frame triggers the assertion. */
    if ((uintptr_t)frame - BT_EXCHANGE_BASE >= FRAME_LIMIT &&
        (uintptr_t)frame - BT_EXCHANGE_BASE >= FRAME_LIMIT) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    if ((uintptr_t)frame >= (uintptr_t)classic_exchange.rx) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    interrupt_lock();
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t flags = classic_exchange.schedule[i] & ~(FRAME_LIMIT - 1);
        classic_exchange.schedule[i] = flags | ((uintptr_t)frame - BT_EXCHANGE_BASE);
    }
    classic_exchange.phase = phase;
    classic_exchange.current = frame;
    radio_schedule_enable(true);
    interrupt_unlock();
}

void radio_frame_phase(RadioFrame *frame, uint8_t phase)
{
    if (classic_exchange.current == frame) {
        classic_exchange.phase = phase;
        radio_schedule_enable(true);
    }
}

void radio_rx_pointer(RadioFrame *frame, unsigned bank, const void *buffer)
{
    frame->rx_pointer[bank] = buffer ? (uintptr_t)buffer - BT_EXCHANGE_BASE : 0x8000;
}

void radio_prepare_rx(RadioLink *link, unsigned bank)
{
    uint8_t *buffer = classic_exchange.rx[link->index][bank];
    link->frame->lmp_rx_pointer[bank] = (uintptr_t)buffer - BT_EXCHANGE_BASE;
    radio_rx_pointer(link->frame, bank, buffer);
    radio_enable_rx(link->frame, bank);
    link->rx_buffer[bank] = buffer;
}

void radio_fill_channels(bool zero_based)
{
    unsigned offset = zero_based ? 0 : 2;
    int8_t channel = 0;
    for (unsigned i = 0; i < 40; ++i, channel += 2)
        classic_exchange.frequencies[0][i] = channel + offset;
    channel = 1;
    for (unsigned i = 0; i < 39; ++i, channel += 2)
        classic_exchange.frequencies[0][i + 40] = channel + offset;
}

void radio_coexistence(void *context)
{
    (void)context;
    slot_timer_reset(coexistence_timer, 6);
    bool held = schedule_flags & LE_RESERVED;
    unsigned available = radio_next_slot();
    if (!held) {
        if (!available) {
            interrupt_lock();
            schedule_flags |= LE_RESERVED;
            radio_schedule_bit(12, true);
            interrupt_unlock();
        }
    } else if (available) {
        interrupt_lock();
        schedule_flags &= ~LE_RESERVED;
        if (schedule_flags & RADIO_ACTIVE)
            apply_phase();
        interrupt_lock();
        if (coexistence_timer) {
            slot_timer_release(coexistence_timer);
            coexistence_timer = 0;
        }
        interrupt_unlock();
        interrupt_unlock();
    }
}
