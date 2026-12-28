#include "bluetooth/classic_radio.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/classic_sleep.h"
#include "bluetooth/discovery.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/role_rx.h"
#include "bluetooth/voice_port.h"
#include "driver/br23.h"
#include <string.h>

static void voice_setup(VoicePort *port)
{
    port->control = 0x6000000;
    port->length = sizeof classic_exchange.voice;
    port->interval = 8;
    port->control &= ~(1u << 16);
    port->timing = 0x8015;
}

void classic_radio_start(void)
{
    classic_exchange.allocated = 0;
    classic_exchange.phase = 0;
    memset(classic_exchange.hopping, 0, sizeof classic_exchange.hopping);
    memset(classic_exchange.last_clock, 0, sizeof classic_exchange.last_clock);
    memset(&classic_exchange, 0, sizeof classic_exchange);
    BT_EXCHANGE_BASE = (uintptr_t)&classic_exchange;
    BT_INTERRUPT_MASK = 0;
    BT_INTERRUPT_MASK = 0xffff0802;
    BT_INTERRUPT_CLEAR = 0xffff;
    BT_SLOT_TIMING = 0x140;
    BT_WINDOW = 0x4000;
    BT_WINDOW_OFFSET = 0;
    BT_TEST_CONTROL = 0;
    BT_TEST_DATA = 0;
    voice_setup(&BT_VOICE[0]);
    voice_setup(&BT_VOICE[1]);
    BT_CONTROL = 0x107;
    BT_RADIO_TIMING = 0x11480a48;
    BT_COMMON_TIMING = 0xad;
    BT_RADIO_DELAY = 0;
    BT_RADIO_GUARD = 0xa04;
    radio_voice_buffers();
    radio_fill_channels(true);
    BT_COMMON_CONTROL |= 1 << 10;
    interrupt_register(IRQ_CLASSIC_RX, 2, classic_rx_irq);

    BT_SLOT_TIMERS->control = 0xff00;
    baseband.timers_used = 0;
    memset(baseband.timers, 0, sizeof baseband.timers);
    interrupt_register(IRQ_CLASSIC_CLOCK, 2, classic_clock_irq);

    baseband.power.client = radio_power_register(&baseband.power, &classic_power_ops);
    baseband.power.deadline = 0;
    classic_exchange.running = 1;
}

void classic_state_reset(void)
{
    baseband.addresses = 0;
    baseband.supervision_timer = 0;
    baseband.peer_state = 0;
    page = NULL;
    page_scan = NULL;
    inquiry = NULL;
    inquiry_scan = NULL;
    random_page = NULL;
    baseband.links.next = &baseband.links;
    baseband.links.previous = &baseband.links;
}

/* The BR23 controller links the discovery, ACL, DUT and role
 * receive paths into a single Classic RF interrupt handler. */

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
        RadioFrame *frame = &classic_exchange.frames[index];
        uint32_t clock = (uint32_t)frame->rx_clock_high << 16;
        clock |= frame->rx_clock_low;
        if (clock == classic_exchange.last_clock[index])
            continue;
        classic_exchange.last_clock[index] = clock;
        if (!discovery_receive(frame))
            radio_receive_frame(frame);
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
