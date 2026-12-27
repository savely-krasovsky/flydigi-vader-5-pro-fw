#pragma code_seg(".text.le.radio")

#include "bluetooth/le_radio.h"
#include "bluetooth/le_slot.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

LeController le_controller;

enum { ANCHOR_LOW = 0, ANCHOR_MODE = 2, ANCHOR_INTERVAL = 7, ANCHOR_HIGH = 14, ANCHOR_COUNT = 17 };
enum { ANCHOR_READ = 2, ANCHOR_WRITE = 5, ANCHOR_BUSY = 2, ANCHOR_ENABLE = 1 << 15 };
enum { SUSPENDED = 1, RESUMED = 2 };

#define SLOT_INDEX(slot) ((uint8_t)((slot) - le_controller.exchange.slots))

/* Synchronize the CPU write buffer between the data and command accesses
 * on this indirect port. Reads issue the command first. */
void le_anchor_write(LeSlot *slot, uint8_t index, unsigned value)
{
    LE_PORT->write_data = value;
    __asm__ volatile("csync;");
    LE_PORT->command = (index << 10) | (SLOT_INDEX(slot) << 4) | ANCHOR_WRITE;
}

unsigned le_offset(const void *memory)
{
    uintptr_t offset = (uintptr_t)memory - (uintptr_t)&le_controller.exchange;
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
    uint16_t length = 0;
    /* Exchange RAM has a pair of words for each field. An empty packet
     * leaves its bank's DMA address untouched. */
    if (!index) {
        if (packet->length) {
            frame->tx0_pointer = le_offset(packet->payload);
            length = packet->length << 8;
        }
        frame->tx0_adv = (packet->header & LE_TYPE) | ((packet->header & LE_ADDRESSES) >> 2);
        frame->tx0_data = length | (frame->tx0_data & SEQUENCE) |
                          ((packet->header & LE_MORE_DATA) ? MORE : 0) |
                          ((packet->header >> LE_LLID_SHIFT) & 3);
    } else {
        if (packet->length) {
            frame->tx1_pointer = le_offset(packet->payload);
            length = packet->length << 8;
        }
        frame->tx1_adv = (packet->header & LE_TYPE) | ((packet->header & LE_ADDRESSES) >> 2);
        frame->tx1_data = length | (frame->tx1_data & SEQUENCE) |
                          ((packet->header & LE_MORE_DATA) ? MORE : 0) |
                          ((packet->header >> LE_LLID_SHIFT) & 3);
    }
    if (slot->override_sequence) {
        if (!index)
            frame->tx0_data = (frame->tx0_data & ~ADDRESS) | ((slot->sequence & 1) << 4);
        else
            frame->tx1_data = (frame->tx1_data & ~ADDRESS) | ((slot->sequence & 1) << 4);
    }
}

void le_set_priority(LeRadio *radio, uint8_t priority)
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
    for (unsigned i = 0; i < LE_INSTANCES; ++i) {
        if ((LE_PORT->enable & (1u << i)) & LE_PORT->pending)
            return true;
        if ((LE_PORT->event_enable & (1u << i)) & LE_PORT->event_pending)
            return true;
    }
    return false;
}

unsigned le_anchor_read(LeSlot *slot, uint8_t index)
{
    LE_PORT->command = (index << 10) | (SLOT_INDEX(slot) << 4) | ANCHOR_READ;
    __asm__ volatile("csync;");
    return LE_PORT->read_data;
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
    uint8_t index = SLOT_INDEX(slot);
    unsigned mask = 1u << index;
    unsigned next = 0x100u << index;
    LE_PORT->enable &= ~mask;
    LE_PORT->enable &= ~next;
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
    uint8_t index = SLOT_INDEX(slot);
    unsigned mask = 1u << index;
    unsigned next = 0x100u << index;
    /* Acknowledge both sources before enabling delivery for this slot. */
    LE_PORT->clear = (LE_PORT->clear & ~mask) | mask;
    LE_PORT->clear = (LE_PORT->clear & ~next) | next;
    LE_PORT->event_enable = (LE_PORT->event_enable & ~next) | next;
    LE_PORT->enable = (LE_PORT->enable & ~mask) | mask;
    LE_PORT->enable = (LE_PORT->enable & ~next) | next;
    LE_PORT->event_enable = (LE_PORT->event_enable & ~mask) | mask;
}

void le_schedule(LeSlot *slot, unsigned start)
{
    le_anchor_write(slot, ANCHOR_INTERVAL, 0);
    le_anchor_write(slot, ANCHOR_LOW, 0);
    le_anchor_write(slot, ANCHOR_HIGH, 0);
    unsigned anchor = start ? start - 1 : 0;
    le_anchor_write(slot, ANCHOR_LOW, (uint16_t)anchor);
    le_anchor_write(slot, ANCHOR_HIGH, (anchor >> 16) | ANCHOR_ENABLE);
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

static unsigned free_slots(LeSlot *slot)
{
    enum { GUARD = 3 };
    if ((LE_PORT->status & ANCHOR_BUSY) || le_event_pending())
        return 0;
    unsigned clock = (uint16_t)le_anchor_read(slot, ANCHOR_LOW);
    clock |= (le_anchor_read(slot, ANCHOR_HIGH) & 255) << 16;
    /* The anchor register holds the start time minus one slot. */
    return clock + 1 <= GUARD ? 0 : clock - GUARD;
}

static uint8_t scan_turn;

void le_arbitrate(void)
{
    enum { SCAN_TIME = 11 };
    enum { SCAN = 1 << LE_SCANNING, INITIATE = 1 << LE_INITIATING };
    if (le_controller.active_slots < 2)
        return;

    uint8_t states = 0;
    unsigned remaining = UINT32_MAX;
    unsigned available = UINT32_MAX;

    /* All eight hardware flags participate. An enabled flag always
     * belongs to one of the two slots allocated by le_slot_alloc. */
    LeExchange *memory = &le_controller.exchange;
    for (unsigned i = 0; i < LE_INSTANCES; ++i) {
        if (memory->instances[i]) {
            LeSlot *slot = &memory->slots[i];
            if (!slot->radio)
                continue;
            uint8_t state = slot->radio->state;
            states |= 1u << state;
            switch (state) {
                case LE_ADVERTISING:
                case LE_CENTRAL:
                case LE_PERIPHERAL:
                    remaining = free_slots(slot);
                    break;
                case LE_SCANNING:
                    le_suspend(slot);
                    remaining = SCAN_TIME;
                    break;
                case LE_INITIATING:
                    le_suspend(slot);
                    remaining = SCAN_TIME;
                    break;
            }
        }
        available = available < remaining ? available : remaining;
    }

    /* Alternate scanning and initiating even when a pending event
     * keeps both requests suspended for this pass. */
    switch (states & (SCAN | INITIATE)) {
        case SCAN:
            scan_turn = LE_SCANNING;
            break;
        case INITIATE:
            scan_turn = LE_INITIATING;
            break;
        case SCAN | INITIATE:
            scan_turn = scan_turn == LE_SCANNING ? LE_INITIATING : LE_SCANNING;
            break;
    }
    for (unsigned i = 0; i < LE_INSTANCES; ++i) {
        if (!memory->instances[i])
            continue;
        LeSlot *slot = &memory->slots[i];
        if (!slot->radio || available < SCAN_TIME)
            continue;
        if (slot->radio->state == LE_SCANNING && scan_turn == LE_SCANNING) {
            le_resume(slot);
            return;
        }
        if (slot->radio->state == LE_INITIATING && scan_turn == LE_INITIATING) {
            le_resume(slot);
            return;
        }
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

#pragma code_seg()

void le_set_callbacks(LeRadio *radio, void *context, const LeCallbacks *callbacks)
{
    radio->context = context;
    radio->callbacks = callbacks;
}

LeSlot *le_slot_alloc(void)
{
    for (int i = 0; i < LE_SLOTS; ++i) {
        if (le_controller.exchange.instances[i])
            continue;
        LeSlot *slot = &le_controller.exchange.slots[i];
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
        LeRadio *radio = &le_controller.exchange.radios[i];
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
    le_controller.exchange.instances[index] = le_offset(radio) | ANCHOR_ENABLE;
}

void le_standby(LeSlot *slot)
{
    slot->radio->state = 0;
    le_disable(slot);
}

LeSlot *le_slot(unsigned index)
{
    return &le_controller.exchange.slots[index];
}

void le_complete_event(LeSlot *slot)
{
    struct LeExtended *extended = slot->extended;
    LeRadio *radio = slot->radio;
    if (extended || !radio)
        return;
    if (radio->consecutive)
        --radio->consecutive;
    switch (radio->state) {
        case LE_ADVERTISING: {
            le_anchor_write(slot, 3, UINT16_MAX);
            unsigned bank = radio->frame.tx_toggle & 1;
            le_prepare_tx(slot, radio->tx[0], bank);
            le_prepare_tx(slot, radio->tx[1], bank ^ 1);
            break;
        }
        case LE_CENTRAL:
        case LE_PERIPHERAL:
            if (radio->instant_valid) {
                uint16_t event = radio->frame.event_count;
                if ((uint16_t)(radio->instant - event - 1) >= 0x7ffe) {
                    radio->instant_valid = 0;
                    radio->instant = 0;
                    le_set_priority(radio, 28);
                }
            }
            if (radio->callbacks && radio->callbacks->event)
                radio->callbacks->event(radio->context, radio->frame.event_count);
            break;
    }
}
