#include "bluetooth/le_worker.h"
#include "reconstruction/literals.h"
#include "bluetooth/format.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller.h"
#include "bluetooth/le_adv.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_pdu.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_receive.h"
#include "bluetooth/le_rx.h"
#include "bluetooth/le_scheduler.h"
#include "bluetooth/le_service.h"
#include "bluetooth/transport.h"
#include <string.h>

static const char le_worker_name[] = "link_layer";
static uint8_t le_event_memory[512];

static LeLink *link_from_entry(ListHead *entry)
{
    return (LeLink *)((uint8_t *)entry - offsetof(LeLink, entry));
}

/* An IRQ reports transmitted fragments. HCI counts whole ACL packets. */
static void acknowledge(LeLink *link)
{
    enum { NUMBER_OF_COMPLETED_PACKETS = 0x13 };
    uint8_t count = 0;
    for (;;) {
        __builtin_pi32v2_csync();
        if (!link->sent_data)
            break;
        le_consume_sent(&link->sent_data);
        ListHead *first = link->outstanding.next;
        if (first != &link->outstanding) {
            LeTransfer *transfer = (LeTransfer *)first;
            if (!--transfer->fragments) {
                le_free(list_detach(first));
                ++count;
            }
        }
    }
    if (count)
        hci_event(NUMBER_OF_COMPLETED_PACKETS, literals.byte_handle_word, 1, link->handle, count);

    for (;;) {
        __builtin_pi32v2_csync();
        if (!link->sent_control)
            break;
        le_consume_sent(&link->sent_control);
        le_control_action(LL_SENT, link, NULL);
        le_run_procedure(link, NULL);
    }
}

void le_process(Worker *worker)
{
    uint8_t *event = packet_pop(le_layer.events);
    if (event) {
        hci_transport->write(HCI_EVENT, event, event[1] + 2);
        packet_release(event);
    }
    unsigned empty;
    bool idle = true;
    LeSlot *slot = le_advertising_slot();
    if (slot) {
        le_rx_deliver(slot->radio, le_peripheral_connected);
        le_control(slot, LE_RX_EMPTY, &empty);
        idle = empty & 1;
    }
    ListHead *head = &le_layer.links;
    for (ListHead *item = head->next, *next; item != head; item = next) {
        LeLink *link = link_from_entry(item);
        next = item->next;
        acknowledge(link);
        le_rx_deliver(link->slot->radio, link->role == 1 ? le_packet : le_receive_data);
        le_run_pending(link);
        if (link->state == LE_TERMINATED) {
            le_close(link);
            hci_event(0xfe, literals.opcode_reason, 0, 0);
        } else {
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

void le_start(void)
{
    enum { MAX_TIME = 2120 };
    le_layer.event_memory = le_event_memory;
    le_layer.links.next = le_layer.links.previous = &le_layer.links;
    le_accept_init();
    le_info.resolving_list.next = le_info.resolving_list.previous = &le_info.resolving_list;

    unsigned octets = le_default_length.octets;
    unsigned time = le_default_length.time;
    le_default_length.max_octets = !octets || octets >= LE_MAX_PAYLOAD ? LE_MAX_PAYLOAD : octets;
    le_default_length.max_time = !time || time >= MAX_TIME ? MAX_TIME : time;
    le_layer.events = packet_pool_init(le_layer.event_memory, sizeof le_event_memory);
    if (!le_layer.events) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_radio_start();
    worker_register(&le_layer.worker, le_worker_name, le_process, &controller_workers);
    memcpy(le_info.features, &literals.le_features, sizeof literals.le_features);
    le_info.version = hci_info.hci_version;
    le_info.manufacturer = hci_info.manufacturer;
    le_info.acl_packets = 8;
    le_info.acl_size = 27;
}

void le_reset(void)
{
    le_adv_disable();
    if (le_layer.count) {
        ListHead *head = &le_layer.links;
        for (ListHead *item = head->next, *next; item != head; item = next) {
            next = item->next;
            le_close(link_from_entry(item));
        }
    }
    if (le_layer.worker.run)
        worker_remove(&le_layer.worker);
    le_radio_stop();
    if (le_layer.events)
        packet_pool_clear(le_layer.events);
    le_start();
}
