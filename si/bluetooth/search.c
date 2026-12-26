#include "bluetooth/random_page.h"
#include "bluetooth/access_code.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include <string.h>

/* BR23 link_rand_page_enable shares classic_rf_code with the slot manager. */
CLASSIC_RF_CODE void radio_random_page(const uint8_t *address, uint32_t timeout_ms)
{
    if (random_page)
        return;
    int active = 0;
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (link->frame)
            ++active;
    }
    if (active >= BR_EDR_LINKS)
        return;
    RadioFrame *frame = radio_frame_alloc();
    if (!frame)
        return;
    random_page = bt_malloc(sizeof *random_page);
    if (!random_page) {
        radio_frame_release(frame);
        return;
    }
    /* The controller clears just the four leading control bytes here. */
    memset(random_page, 0, offsetof(struct RandomPage, attempts));
    radio_frame_power(frame, 4);
    /* Both LMP descriptors share the first RX buffer. Bank one can
     * belong to a new request after publishing the first pointer. */
    uint8_t *received = random_page->received;
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(received);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(received);
    radio_rx_pointer(frame, 0, received);
    radio_rx_pointer(frame, 1, random_page->received);
    memcpy(random_page->remote.peer.address, address, 6);
    memcpy(random_page->address, hci_info.address, 6);
    struct RandomPage *request = random_page;
    radio_access_parity(request->remote.peer.parity, address);
    radio_access_parity(request->parity, hci_info.address);
    /* Vendor search complements only the low 32 of the 34 parity bits. */
    uint8_t *parity = request->remote.peer.parity;
    parity[0] ^= 0xff;
    parity[1] ^= 0xff;
    parity[2] ^= 0xff;
    parity[3] ^= 0xff;
    request->found = 0;
    request->lt_address = radio_allocate_address();
    request->clock_offset = classic_device.clock_base;
    request->frame = frame;
    request->state = SEARCH_PENDING;
    memset(request->response, 0, sizeof request->response);
    request = random_page;
    /* A probe sends four parity octets. Neither buffer is word-aligned. */
    parity = request->remote.peer.parity;
    request->response[0] = parity[0];
    request->response[1] = parity[1];
    request->response[2] = parity[2];
    request->response[3] = parity[3];
    /* Latching the clock can overlap a new search. Complete this
     * request's timeout and activity before scheduling the live owner. */
    if (timeout_ms)
        request->timeout = classic_clock_add(classic_clock(), timeout_ms * 1000 / BT_SLOT_US);
    baseband.state |= 0x80;
    request->activity.kind = RADIO_TWS_SEARCH;
    request->activity.slots = 100;
    request->activity.quota = 1;
    request->activity.priority = 1;
    request->activity.ops = &search_ops;
    request->activity.profile = 1;
    radio_idle_disable();
    activity_add(&random_page->activity);
}
