#include "bluetooth/le_radio.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

LeExchange le_exchange;

enum { ANCHOR_LOW = 0, ANCHOR_MODE = 2, ANCHOR_INTERVAL = 7, ANCHOR_HIGH = 14, ANCHOR_COUNT = 17 };
enum { ANCHOR_READ = 2, ANCHOR_WRITE = 5, ANCHOR_BUSY = 2, ANCHOR_ENABLE = 1 << 15 };
enum { SUSPENDED = 1, RESUMED = 2 };

static inline uint8_t slot_number(LeSlot *slot)
{
    return slot - le_exchange.slots;
}

void le_anchor_write(LeSlot *slot, unsigned index, unsigned value)
{
    LE_PORT->write_data = value;
    unsigned command = (index << 10) | (slot_number(slot) << 4) | ANCHOR_WRITE;
    __builtin_pi32v2_csync();
    LE_PORT->command = command;
}

unsigned le_anchor_read(LeSlot *slot, unsigned index)
{
    LE_PORT->command = (index << 10) | (slot_number(slot) << 4) | ANCHOR_READ;
    __builtin_pi32v2_csync();
    return LE_PORT->read_data;
}

unsigned le_offset(const void *memory)
{
    uintptr_t offset = (uintptr_t)memory - (uintptr_t)&le_exchange;
    if (offset >= UINT16_MAX) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return offset;
}

void le_prepare_tx(LeSlot *slot, const LePacket *packet, unsigned index)
{
    enum { SEQUENCE = 4, MORE = 8, ADDRESS = 16 };
    LeFrame *frame = &slot->radio->frame;
    unsigned bank = index != 0;
    if (packet->length)
        frame->tx_pointer[bank] = le_offset(packet->payload);
    frame->tx_adv[bank] = (packet->header & LE_TYPE) | ((packet->header & LE_ADDRESSES) >> 2);
    frame->tx_data[bank] = (packet->length << 8) | (frame->tx_data[bank] & SEQUENCE) |
                           ((packet->header & LE_MORE_DATA) ? MORE : 0) |
                           ((packet->header >> LE_LLID_SHIFT) & 3);
    if (slot->override_sequence)
        frame->tx_data[bank] = (frame->tx_data[bank] & ~ADDRESS) | ((slot->sequence & 1) << 4);
}

void le_set_priority(LeRadio *radio, unsigned priority)
{
    enum { HELD = 1 << 5, LEVEL = 31 };
    if (priority)
        radio->priority = (radio->priority & ~LEVEL) | (priority & LEVEL);
    if (!(radio->priority & HELD)) {
        radio->frame.priority = priority;
        radio->frame.priority_status = priority;
    }
}

bool le_event_pending(void)
{
    for (unsigned i = 0; i < 8; ++i) {
        if ((LE_PORT->enable & (1u << i)) & LE_PORT->pending)
            return true;
        if ((LE_PORT->event_enable & (1u << i)) & LE_PORT->event_pending)
            return true;
    }
    return false;
}

void le_anchor_stop(LeSlot *slot)
{
    le_anchor_write(slot, ANCHOR_HIGH, 0);
}

void le_disable(LeSlot *slot)
{
    le_anchor_stop(slot);
    while (LE_PORT->status & ANCHOR_BUSY) {
    }
    unsigned mask = 1u << slot_number(slot);
    LE_PORT->enable &= ~mask;
    LE_PORT->enable &= ~(mask << 8);
    LE_PORT->event_enable &= ~mask;
}

void le_suspend(LeSlot *slot)
{
    if (slot->radio->substate != SUSPENDED) {
        slot->radio->substate = SUSPENDED;
        le_disable(slot);
    }
}

void le_enable_interrupts(LeSlot *slot)
{
    unsigned mask = 1u << slot_number(slot);
    LE_PORT->clear |= mask;
    LE_PORT->clear |= mask << 8;
    LE_PORT->event_enable |= mask << 8;
    LE_PORT->enable |= mask;
    LE_PORT->enable |= mask << 8;
    LE_PORT->event_enable |= mask;
}

void le_schedule(LeSlot *slot, unsigned start)
{
    le_anchor_write(slot, ANCHOR_INTERVAL, 0);
    le_anchor_write(slot, ANCHOR_LOW, 0);
    le_anchor_write(slot, ANCHOR_HIGH, 0);
    if (start)
        --start;
    le_anchor_write(slot, ANCHOR_LOW, (uint16_t)start);
    le_anchor_write(slot, ANCHOR_HIGH, (start >> 16) | ANCHOR_ENABLE);
}

void le_enable(LeSlot *slot, unsigned start)
{
    le_enable_interrupts(slot);
    le_schedule(slot, start);
}

void le_resume(LeSlot *slot)
{
    if (slot->radio->substate != RESUMED) {
        slot->radio->substate = RESUMED;
        le_enable(slot, 0);
    }
}

void le_hold(LeRadio *radio, unsigned count)
{
    if (radio->hold < count)
        radio->hold = count;
}

void le_latency_disable(LeSlot *slot)
{
    enum { USE_LATENCY = 1 << 11 };
    slot->radio->latency_state = 1;
    le_anchor_write(slot, ANCHOR_MODE, le_anchor_read(slot, ANCHOR_MODE) & (uint16_t)~USE_LATENCY);
}

unsigned le_clock(LeSlot *slot)
{
    uint16_t low = le_anchor_read(slot, ANCHOR_LOW);
    return low | ((le_anchor_read(slot, ANCHOR_HIGH) & 255) << 16);
}

void le_radio_free(LeRadio *radio)
{
    if (radio)
        radio->in_use = 0;
}

void le_set_callbacks(LeRadio *radio, void *context, const LeCallbacks *callbacks)
{
    radio->context = context;
    radio->callbacks = callbacks;
}

LeSlot *le_slot_alloc(void)
{
    for (int i = 0; i < LE_SLOTS; ++i) {
        if (le_exchange.instances[i])
            continue;
        LeSlot *slot = &le_exchange.slots[i];
        memset(slot, 0, sizeof *slot);
        for (uint8_t word = 0; word < ANCHOR_COUNT; ++word)
            le_anchor_write(slot, word, 0);
        return slot;
    }
    cpu_assert_debug();
    for (;;) {
    }
}

LeRadio *le_radio_alloc(void)
{
    for (int i = 0; i < LE_SLOTS; ++i) {
        LeRadio *radio = &le_exchange.radios[i];
        if (!radio->in_use) {
            memset(radio, 0, sizeof *radio);
            radio->in_use = 1;
            return radio;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}

void le_attach(unsigned index, LeRadio *radio)
{
    le_exchange.instances[index] = le_offset(radio) | ANCHOR_ENABLE;
}

void le_standby(LeSlot *slot)
{
    slot->radio->state = 0;
    le_disable(slot);
}
