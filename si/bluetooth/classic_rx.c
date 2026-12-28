#include "bluetooth/classic_radio.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/discovery.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/radio_switch.h"
#include "driver/br23.h"

/* The BR23 controller links the discovery, ACL, DUT and role
 * receive paths into a single Classic RF interrupt handler. */
#pragma code_seg(".text.classic_rf_code.receive")

enum {
    TX_COMPLETE = 1,
    RX_COMPLETE = 2,
    FRAME_END = 4,
    SLOT_END = 1 << 10,
    WAKE = 1 << 11,
};

static void receive_frames(void)
{
    for (unsigned index = 0; index < RADIO_FRAMES; index++) {
        if (!(classic_exchange.allocated & (1u << index)))
            continue;
        /* The completion check reads high then low. Synchronization
         * later samples the descriptor again in the opposite order. */
        size_t offset = index * sizeof(RadioFrame);
        const RadioFrame *sample =
            (const RadioFrame *)((const uint8_t *)&classic_exchange.frames + offset);
        uint32_t clock = (uint32_t)sample->rx_clock_high << 16;
        clock |= sample->rx_clock_low;
        if (clock == classic_exchange.last_clock[index])
            continue;
        /* Keep the slot and first discovery owner together at the handoff. */
        const uint8_t *slot = (const uint8_t *)&classic_exchange + offset;
        __asm__ volatile("" : : "r"(&inquiry_scan), "r"(slot));
        RadioFrame *frame = &classic_exchange.frames[index];
        classic_exchange.last_clock[index] = clock;
        if (!discovery_receive(frame)) {
            /* Retain the TX headers across the active link walk. */
            __asm__ volatile("" : : "r"(frame->tx_header));
            radio_receive_frame(frame);
        }
    }
}

INTERRUPT void classic_rx_irq(void)
{
    if (BT_INTERRUPT_STATUS & TX_COMPLETE)
        BT_INTERRUPT_CLEAR |= TX_COMPLETE;
    if (BT_INTERRUPT_STATUS & RX_COMPLETE) {
        BT_INTERRUPT_CLEAR |= RX_COMPLETE;
        receive_frames();
    }
    if (BT_INTERRUPT_STATUS & SLOT_END)
        BT_INTERRUPT_CLEAR |= SLOT_END;
    if (BT_INTERRUPT_STATUS & BT_DISCOVERY_ALARM) {
        BT_INTERRUPT_CLEAR |= BT_DISCOVERY_ALARM;
        discovery_timeout();
        radio_role_timeout();
    }
    if (BT_INTERRUPT_STATUS & WAKE)
        BT_INTERRUPT_CLEAR |= WAKE;
    if (BT_INTERRUPT_STATUS & FRAME_END)
        BT_INTERRUPT_CLEAR |= FRAME_END;
}
