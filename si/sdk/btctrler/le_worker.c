#include "sdk/btctrler/le_worker.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/le_adv.h"
#include "sdk/btctrler/le_callbacks.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_connection.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_pdu.h"
#include "sdk/btctrler/le_receive.h"
#include "sdk/btctrler/le_rx.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/transport.h"

const char le_worker_name[] = "link_layer";

static unsigned complete_fragment(LeLink *link)
{
    ListHead *first = link->outstanding.next;
    if (first == &link->outstanding)
        return 0;
    LeTransfer *transfer = (LeTransfer *)first;
    if (--transfer->fragments)
        return 0;
    le_free(list_detach(first));
    return 1;
}

/* The interrupt counts fragments, and HCI whole ACL packets. */
static void acknowledge(LeLink *link)
{
    uint8_t count = 0;
    for (;;) {
        __builtin_pi32v2_csync();
        if (!link->sent_data)
            break;
        le_consume_sent(&link->sent_data);
        count += complete_fragment(link);
    }
    if (count)
        hci_event(HCI_EVENT_COMPLETED_PACKETS, "1H2", 1, link->handle, count);

    for (;;) {
        __builtin_pi32v2_csync();
        if (!link->sent_control)
            break;
        le_consume_sent(&link->sent_control);
        le_control_action(LL_SENT, link, NULL);
        le_run_procedure(link, NULL);
    }
}

/* The list head belongs to LeLayer, so it has no enclosing LeLink. */
static inline LeLink *active_link(void *entry)
{
    if (entry == &le_layer.links)
        return NULL;
    return le_link_from_entry(entry);
}

void le_process(Worker *worker)
{
    uint8_t *event = packet_pop(le_layer.events);
    if (event) {
        hci_transport->write(HCI_EVENT, event, event[1] + 2);
        packet_release(event);
    }
    unsigned idle = 1;
    LeSlot *slot = le_advertising_slot();
    if (slot) {
        le_rx_deliver(slot->radio, le_peripheral_connected);
        unsigned empty;
        le_control(slot, LE_RX_EMPTY, &empty);
        idle = empty & 1;
    }
    for (ListHead *current = le_layer.links.next;;) {
        LeLink *link = active_link(current);
        if (!link)
            break;
        /* A terminated link is removed and freed during this pass. */
        current = link->entry.next;
        acknowledge(link);
        if (link->role == LE_ROLE_PERIPHERAL)
            le_rx_deliver(link->slot->radio, le_packet);
        else
            le_rx_deliver(link->slot->radio, le_receive_data);
        le_run_due(link, &link->after_event, link->event_count);
        if (link->state == LE_TERMINATED) {
            le_close(link);
            hci_event(HCI_EVENT_TEST_CONNECTION, "11", 0, 0);
        } else {
            unsigned empty;
            le_control(link->slot, LE_RX_EMPTY, &empty);
            idle &= empty;
        }
    }
    if (idle && packet_pool_empty(le_layer.events)) {
        worker->delay = 0;
        worker->ready = 0;
    }
}

void le_wake(void)
{
    worker_wake(&le_layer.worker);
}
