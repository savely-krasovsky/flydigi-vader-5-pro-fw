#include "sdk/btctrler/le_radio.h"
#include "driver/br23.h"
#include "kernel/assert.h"

LeController le_controller;

/* A command to the anchor port has the word, the slot and the direction. */
enum { ANCHOR_READ = 2, ANCHOR_WRITE = 5 };

#define SLOT_INDEX(slot) ((uint8_t)((slot) - le_controller.exchange.slots))
#define ANCHOR_COMMAND(slot, word, direction)                                                      \
    (((word) << 10) | (SLOT_INDEX(slot) << 4) | (direction))

/* The data has to reach the port before the command that uses it. */
void le_anchor_write(LeSlot *slot, uint8_t index, unsigned value)
{
    LE_PORT->write_data = value;
    __asm__ volatile("csync;");
    LE_PORT->command = ANCHOR_COMMAND(slot, index, ANCHOR_WRITE);
}

unsigned le_offset(const void *memory)
{
    uintptr_t offset = (uintptr_t)memory - (uintptr_t)&le_controller.exchange;
    BR23_ASSERT(offset < UINT16_MAX);
    return offset;
}

void le_prepare_tx(LeSlot *slot, const LePacket *packet, unsigned index)
{
    enum { SEQUENCE = 4, MORE = 8, ADDRESS = 16 };
    LeFrame *frame = &slot->radio->frame;
    uint16_t length = 0;
    /* An empty packet leaves the DMA address of its bank untouched. */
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
    if (priority)
        radio->priority = (radio->priority & ~LE_PRIORITY_LEVEL) | (priority & LE_PRIORITY_LEVEL);
    if (!(radio->priority & LE_PRIORITY_HELD)) {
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
    LE_PORT->command = ANCHOR_COMMAND(slot, index, ANCHOR_READ);
    __asm__ volatile("csync;");
    return LE_PORT->read_data;
}

void le_anchor_stop(LeSlot *slot)
{
    le_anchor_write(slot, ANCHOR_CLOCK_HIGH, 0);
}

void le_disable(LeSlot *slot)
{
    le_anchor_stop(slot);
    while (LE_PORT->status & LE_RADIO_BUSY) {
    }
    uint8_t index = SLOT_INDEX(slot);
    unsigned mask = 1u << index;
    unsigned received = 1u << (index + LE_RX_INTERRUPT);
    LE_PORT->enable &= ~mask;
    LE_PORT->enable &= ~received;
    LE_PORT->event_enable &= ~mask;
}

void le_suspend(LeSlot *slot)
{
    if (slot->radio->substate != LE_SUSPENDED) {
        slot->radio->substate = LE_SUSPENDED;
        le_disable(slot);
    }
}

void le_enable_interrupts(LeSlot *slot)
{
    uint8_t index = SLOT_INDEX(slot);
    unsigned mask = 1u << index;
    unsigned received = 1u << (index + LE_RX_INTERRUPT);
    /* Acknowledge both sources before enabling delivery for this slot. */
    LE_PORT->clear = (LE_PORT->clear & ~mask) | mask;
    LE_PORT->clear = (LE_PORT->clear & ~received) | received;
    LE_PORT->event_enable = (LE_PORT->event_enable & ~received) | received;
    LE_PORT->enable = (LE_PORT->enable & ~mask) | mask;
    LE_PORT->enable = (LE_PORT->enable & ~received) | received;
    LE_PORT->event_enable = (LE_PORT->event_enable & ~mask) | mask;
}

void le_schedule(LeSlot *slot, unsigned start)
{
    le_anchor_write(slot, ANCHOR_BIT_OFFSET, 0);
    le_anchor_write(slot, ANCHOR_CLOCK_LOW, 0);
    le_anchor_write(slot, ANCHOR_CLOCK_HIGH, 0);
    unsigned anchor = start ? start - 1 : 0;
    le_anchor_write(slot, ANCHOR_CLOCK_LOW, (uint16_t)anchor);
    le_anchor_write(slot, ANCHOR_CLOCK_HIGH, (anchor >> 16) | ANCHOR_VALID);
}

void le_enable(LeSlot *slot, unsigned start)
{
    le_enable_interrupts(slot);
    le_schedule(slot, start);
}

void le_resume(LeSlot *slot)
{
    if (slot->radio->substate != LE_RESUMED) {
        slot->radio->substate = LE_RESUMED;
        le_enable(slot, 0);
    }
}

static unsigned free_slots(LeSlot *slot)
{
    enum { GUARD = 3 };
    if ((LE_PORT->status & LE_RADIO_BUSY) || le_event_pending())
        return 0;
    unsigned clock = (uint16_t)le_anchor_read(slot, ANCHOR_CLOCK_LOW);
    clock |= (le_anchor_read(slot, ANCHOR_CLOCK_HIGH) & ANCHOR_HIGH_BITS) << 16;
    /* The anchor register holds the start time minus one slot. */
    return clock + 1 <= GUARD ? 0 : clock - GUARD;
}

/* A scan or an initiator needs this many free slots. */
enum { SCAN_SLOTS = 11 };

/* Suspend a scanner or an initiator until le_arbitrate resumes one. */
static unsigned available_slots(LeSlot *slot, uint8_t state)
{
    switch (state) {
        case LE_ADVERTISING:
        case LE_CENTRAL:
        case LE_PERIPHERAL:
            return free_slots(slot);
        case LE_SCANNING:
        case LE_INITIATING:
            le_suspend(slot);
            return SCAN_SLOTS;
        default:
            return UINT32_MAX;
    }
}

static uint8_t scan_turn;

/* Alternate scanning and initiating even when a pending event keeps both
 * suspended for this pass. */
static void take_turn(unsigned states)
{
    enum { SCAN = 1 << LE_SCANNING, INITIATE = 1 << LE_INITIATING };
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
        default:
            break;
    }
}

void le_arbitrate(void)
{
    if (le_controller.active_slots < 2)
        return;

    uint8_t states = 0;
    unsigned available = UINT32_MAX;

    /* All eight instances of the hardware are checked. An enabled one
     * always belongs to one of the two slots of le_slot_alloc. */
    LeExchange *memory = &le_controller.exchange;
    for (unsigned i = 0; i < LE_INSTANCES; ++i) {
        if (!memory->instances[i])
            continue;
        LeSlot *slot = &memory->slots[i];
        if (!slot->radio)
            continue;
        uint8_t state = slot->radio->state;
        states |= 1u << state;
        unsigned slots = available_slots(slot, state);
        available = available < slots ? available : slots;
    }

    take_turn(states);
    for (unsigned i = 0; i < LE_INSTANCES; ++i) {
        if (!memory->instances[i])
            continue;
        LeSlot *slot = &memory->slots[i];
        if (!slot->radio || available < SCAN_SLOTS)
            continue;
        uint8_t state = slot->radio->state;
        if ((state == LE_SCANNING || state == LE_INITIATING) && state == scan_turn) {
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
    slot->radio->latency_state = LE_LATENCY_DISABLED;
    le_anchor_write(slot, ANCHOR_MODE,
                    le_anchor_read(slot, ANCHOR_MODE) & (uint16_t)~ANCHOR_USE_LATENCY);
}

unsigned le_clock(LeSlot *slot)
{
    uint16_t low = le_anchor_read(slot, ANCHOR_CLOCK_LOW);
    return low | ((le_anchor_read(slot, ANCHOR_CLOCK_HIGH) & ANCHOR_HIGH_BITS) << 16);
}

void le_set_callbacks(LeRadio *radio, void *context, const LeCallbacks *callbacks)
{
    radio->context = context;
    radio->callbacks = callbacks;
}

LeSlot *le_slot(unsigned index)
{
    return &le_controller.exchange.slots[index];
}
