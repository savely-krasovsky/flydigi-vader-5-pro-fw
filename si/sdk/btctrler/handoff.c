#include "sdk/btctrler/handoff.h"
#include "sdk/btctrler/bulk.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/inquiry.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/random_page.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"
#include "kernel/interrupt.h"

void discovery_cancel_alarm(void)
{
    BT_INTERRUPT_CLEAR |= BT_DISCOVERY_ALARM;
    BT_INTERRUPT_MASK &= ~BT_DISCOVERY_ALARM;
}

void radio_stop_random_page(void)
{
    interrupt_lock();
    if (random_page) {
        radio_release_address(random_page->lt_address);
        radio_search_leave();
        activity_remove(&random_page->activity);
        radio_idle_enable();
        baseband.state &= ~BASEBAND_SEARCH;
        if (random_page->frame)
            radio_frame_release(random_page->frame);
        bt_free(random_page);
        random_page = NULL;
    }
    interrupt_unlock();
}

void radio_prepare_rx(RadioLink *link, unsigned bank)
{
    /* Publish both DMA offsets to one descriptor. Recheck ownership before enabling RX. */
    RadioFrame *frame = link->frame;
    uint8_t *buffer = classic_exchange.rx[link->index][bank];
    frame->lmp_rx_pointer[bank] = (uintptr_t)buffer - BT_EXCHANGE_BASE;
    radio_rx_pointer(frame, bank, buffer);
    radio_enable_rx(link->frame, bank);
    link->rx_buffer[bank] = buffer;
}

void radio_stop_inquiry(void)
{
    struct Inquiry *request = inquiry;
    if (!request)
        return;
    discovery_cancel_alarm();
    activity_remove(&request->activity);
    radio_idle_enable();
    if (inquiry->result.eir) {
        bt_free(inquiry->result.eir);
        inquiry->result.eir = NULL;
    }
    radio_frame_release(inquiry->frame);
    bt_free(inquiry);
    inquiry = NULL;
}
