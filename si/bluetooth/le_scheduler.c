#include "bluetooth/le_scheduler.h"
#include "bluetooth/le_slot.h"
#include "bluetooth/le_rx.h"
#include "bluetooth/packet_pool.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { HELD = 32, LEVEL = 31, HIGH = 30 };

unsigned le_next_slot(void)
{
    enum { RESERVED = 1 << 6, GUARD = 4, ANCHOR_BUSY = 2, HELD_SLOT = 0x55aa };
    enum { MIN_LEAD = 3, MAX_LEAD = 13 };
    if (!le_controller.active_slots)
        return UINT32_MAX;

    LeExchange *memory = &le_controller.exchange;
    int i;
    LeRadio *first;
    uint8_t highest = 0;
    unsigned blocked = 0;
    for (i = 0; i < LE_SLOTS; ++i) {
        if (!memory->instances[i])
            continue;
        first = memory->slots[i].radio;
        unsigned priority = first->priority;
        if (priority >= RESERVED)
            return 0;
        if (priority & HELD)
            blocked = HELD_SLOT;
        if ((priority & LEVEL) > highest)
            highest = priority & LEVEL;
    }

    unsigned available = UINT32_MAX;
    /* The clock may reload between two reads. In that case retry the
     * scan and retain the tightest deadline seen so far. */
    bool reloaded;
    do {
        if (LE_PORT->status & ANCHOR_BUSY)
            return blocked;
        reloaded = false;
        for (i = 0; i < LE_SLOTS; ++i) {
            if (!memory->instances[i])
                continue;
            LeSlot *slot = &memory->slots[i];
            unsigned start = le_clock(slot);
            if (start && start <= GUARD)
                return blocked;
            unsigned now = le_clock(slot);
            if (!start && now > start) {
                reloaded = true;
                break;
            }
            if (now <= GUARD)
                return blocked;
            now -= GUARD;
            if (available > now) {
                first = slot->radio;
                available = now;
            }
        }
    } while (reloaded);

    if (available == UINT32_MAX)
        return UINT32_MAX;
    /* The earliest deadline owns the reservation, even if another slot
     * supplied the highest priority. A hold also needs three clear slots. */
    uint8_t *priority = &first->priority;
    if (blocked) {
        if (highest != HIGH || available < MIN_LEAD || available > MAX_LEAD ||
            (LE_PORT->status & ANCHOR_BUSY))
            return blocked;
        *priority = (*priority & (HELD | LEVEL)) | RESERVED;
        return 0;
    }
    if (highest == HIGH && available <= MAX_LEAD) {
        *priority = (*priority & (HELD | LEVEL)) | RESERVED;
        return 0;
    }
    if (LE_PORT->status & ANCHOR_BUSY)
        available = 0;
    return available;
}

void le_radio_start(void)
{
    BT_LE_ENABLE |= 1;
    LE_CONTROL = 1;
    LE_PORT->event_trigger = 0x1801;
    LeExchange *memory = &le_controller.exchange;
    BT_LE_BASE = (uintptr_t)memory;
    BT_LE_END = (uintptr_t)(memory + 1);
    memset((void *)memory->instances, 0, sizeof memory->instances);
    controller.le_rx = packet_pool_init(memory->receive_pool, sizeof memory->receive_pool);
    controller.le_tx = packet_pool_init(memory->transmit_pool, sizeof memory->transmit_pool);
    interrupt_register(IRQ_LE_EVENT, 2, le_event_irq);
    interrupt_register(IRQ_LE_RX, 2, le_rx_irq);

    LE_CONTROL |= 1u << 13;
    LE_CONTROL |= 1u << 14;
    LE_CONTROL &= ~(1u << 4);
    LE_CONTROL = (LE_CONTROL & ~0x1f00u) | 0xc00;
    LE_TX_PHASE = (LE_TX_PHASE & ~1023u) | 120;
    LE_TX_PHASE |= 0xf000;
    LE_SLOT_PHASE = (LE_SLOT_PHASE & ~1023u) | 100;
    LE_TURNAROUND = (LE_TURNAROUND & ~255u) | 90;
    LE_TURNAROUND = (LE_TURNAROUND & ~0xff00u) | (120u << 8);
    LE_RX_DELAY = (LE_RX_DELAY & ~255u) | 30;
    LE_GUARD = (LE_GUARD & ~255u) | 10;
    LE_GUARD = (LE_GUARD & ~0xff00u) | (10u << 8);
}

void le_radio_stop(void)
{
    /* The hardware has eight instance registers. Only indices 0 and 1
     * have backing slots on this board. Shutdown skips the first. */
    LeExchange *memory = &le_controller.exchange;
    for (unsigned i = 0, remaining = LE_INSTANCES; remaining; ++i, --remaining) {
        if (i && memory->instances[i])
            le_slot_close(&memory->slots[i]);
    }
    if (controller.le_tx && controller.le_rx) {
        packet_pool_clear(controller.le_tx);
        packet_pool_clear(controller.le_rx);
    }
    LE_CONTROL = 0;
}
