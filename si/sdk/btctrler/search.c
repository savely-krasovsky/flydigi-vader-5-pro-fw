#include "include_lib/btctrler/search.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/random_page.h"
#include "sdk/btctrler/slots.h"
#include <string.h>

enum { SEARCH_POWER = 4, SEARCH_SLOTS = 100 };

void radio_random_page(const uint8_t *address, uint32_t timeout_ms)
{
    if (random_page)
        return;
    if (radio_active_links() >= BR_EDR_LINKS)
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
    radio_frame_power(frame, SEARCH_POWER);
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
    request->found = SEARCH_PROBE;
    request->lt_address = radio_allocate_address();
    request->clock_offset = classic_device.clock_base;
    request->frame = frame;
    request->state = TURN_PENDING;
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
    baseband.state |= BASEBAND_SEARCH;
    activity_init(&request->activity, RADIO_TWS_SEARCH, SEARCH_SLOTS, 1, &search_ops);
    radio_idle_disable();
    activity_add(&random_page->activity);
}
