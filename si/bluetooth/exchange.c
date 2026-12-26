#include "bluetooth/exchange.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/slot_mask.h"
#include "bluetooth/radio_config.h"
#include "driver/br23.h"
#include "system/fault.h"

ClassicExchange classic_exchange;
uint8_t coexistence_timer;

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
    ListHead *head = &baseband.links;
    ListHead *item = head->next;
    uint8_t count = 0;
    for (; item != head; item = item->next) {
        RadioLink *link = (RadioLink *)item;
        if (link->frame && !(link->link_flags & LINK_TWS))
            ++count;
    }
    return count > 1;
}

void radio_frame_select(RadioFrame *frame, uint8_t phase)
{
    /* The exchange base is a live register. Hardware gets a second
     * sample before an out-of-range frame triggers the assertion. */
    uint32_t offset = (uintptr_t)frame - BT_EXCHANGE_BASE;
    if (offset >= RADIO_FRAME_LIMIT)
        offset = (uintptr_t)frame - BT_EXCHANGE_BASE;
    if (offset >= RADIO_FRAME_LIMIT || (uintptr_t)frame >= (uintptr_t)classic_exchange.rx) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    interrupt_lock();
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t flags = classic_exchange.schedule[i] & ~(RADIO_FRAME_LIMIT - 1);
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

void radio_prepare_rx(RadioLink *link, unsigned bank)
{
    uint8_t *buffer = classic_exchange.rx[link->index][bank];
    link->frame->lmp_rx_pointer[bank] = (uintptr_t)buffer - BT_EXCHANGE_BASE;
    radio_rx_pointer(link->frame, bank, buffer);
    radio_enable_rx(link->frame, bank);
    link->rx_buffer[bank] = buffer;
}

void radio_fill_channels(uint8_t zero_based)
{
    /* The carrier test uses MHz above 2400, normal operation above 2402. */
    uint8_t *table = classic_exchange.frequencies[0];
    unsigned offset = 2 * !zero_based;
    for (int8_t channel = 0; channel < 79; channel += 2)
        *table++ = channel + offset;
    for (int8_t channel = 1; channel < 79; channel += 2)
        *table++ = channel + offset;
}

CLASSIC_RF_CODE void radio_coexistence(void *context)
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
            radio_apply_phase();
        interrupt_lock();
        if (coexistence_timer) {
            slot_timer_release(coexistence_timer);
            coexistence_timer = 0;
        }
        interrupt_unlock();
        interrupt_unlock();
    }
}
