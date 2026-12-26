#include "bluetooth/bulk.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/discovery.h"
#include "bluetooth/inquiry.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/random_page.h"
#include "driver/br23.h"
#include "system/interrupt.h"

/* Discovery shutdown and the first ACL receive banks share a Classic RF
 * region. Inquiry stop uses a local call to the alarm helper. */
#define HANDOFF_CODE __attribute__((section(".text.classic_rf_code.handoff")))

HANDOFF_CODE void discovery_cancel_alarm(void)
{
    BT_INTERRUPT_CLEAR |= BT_DISCOVERY_ALARM;
    BT_INTERRUPT_MASK &= ~BT_DISCOVERY_ALARM;
}

HANDOFF_CODE void radio_stop_random_page(void)
{
    interrupt_lock();
    if (random_page) {
        radio_release_address(random_page->lt_address);
        BT_TEST_PATTERN &= ~4u;
        BT_CONTROL &= ~(1u << 19);
        BT_CONTROL &= ~(1u << 16);
        activity_remove(&random_page->activity);
        radio_idle_enable();
        baseband.state &= ~0x80u;
        if (random_page->frame)
            radio_frame_release(random_page->frame);
        bt_free(random_page);
        random_page = NULL;
    }
    interrupt_unlock();
}

HANDOFF_CODE void radio_prepare_rx(RadioLink *link, unsigned bank)
{
    /* Publish both DMA offsets to one descriptor. Recheck ownership before enabling RX. */
    RadioFrame *frame = link->frame;
    uint8_t *buffer = classic_exchange.rx[link->index][bank];
    frame->lmp_rx_pointer[bank] = (uintptr_t)buffer - BT_EXCHANGE_BASE;
    radio_rx_pointer(frame, bank, buffer);
    radio_enable_rx(link->frame, bank);
    link->rx_buffer[bank] = buffer;
}

HANDOFF_CODE void radio_stop_inquiry(void)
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
