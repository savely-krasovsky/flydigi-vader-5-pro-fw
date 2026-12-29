#include "sdk/btctrler/discovery_irq.h"
#include "sdk/btctrler/classic_radio.h"
#include "sdk/btctrler/acl_receive.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/classic_sleep.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/role_rx.h"
#include "sdk/btctrler/slot_timer.h"
#include "sdk/btctrler/voice.h"
#include "sdk/btctrler/voice_dma.h"
#include "sdk/btctrler/voice_port.h"
#include "driver/br23.h"
#include <string.h>

enum { CLASSIC_PRIORITY = 2 };

/* The start values below that are written as plain numbers have no known meaning. */
static void voice_setup(VoicePort *port)
{
    port->control = ESCO_EV3_INTERVAL << VOICE_INTERVAL_SHIFT;
    port->length = sizeof classic_exchange.voice;
    port->interval = VOICE_SCO;
    port->control &= ~VOICE_ENABLE;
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
    BT_COMMON_CONTROL |= COMMON_BIT_10;
    interrupt_register(IRQ_CLASSIC_RX, CLASSIC_PRIORITY, classic_rx_irq);

    BT_SLOT_TIMERS->control = ((1u << CLASSIC_TIMERS) - 1) << TIMER_ACK;
    baseband.timers_used = 0;
    memset(baseband.timers, 0, sizeof baseband.timers);
    interrupt_register(IRQ_CLASSIC_CLOCK, CLASSIC_PRIORITY, classic_clock_irq);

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
    if (BT_INTERRUPT_STATUS & BT_INTERRUPT_BIT_0)
        BT_INTERRUPT_CLEAR |= BT_INTERRUPT_BIT_0;
    if (BT_INTERRUPT_STATUS & BT_FRAME_RECEIVED) {
        BT_INTERRUPT_CLEAR |= BT_FRAME_RECEIVED;
        receive_frames();
    }
    if (BT_INTERRUPT_STATUS & BT_INTERRUPT_BIT_10)
        BT_INTERRUPT_CLEAR |= BT_INTERRUPT_BIT_10;
    if (BT_INTERRUPT_STATUS & BT_DISCOVERY_ALARM) {
        BT_INTERRUPT_CLEAR |= BT_DISCOVERY_ALARM;
        discovery_timeout();
        radio_role_timeout();
    }
    if (BT_INTERRUPT_STATUS & BT_INTERRUPT_BIT_11)
        BT_INTERRUPT_CLEAR |= BT_INTERRUPT_BIT_11;
    if (BT_INTERRUPT_STATUS & BT_WOKEN)
        BT_INTERRUPT_CLEAR |= BT_WOKEN;
}
