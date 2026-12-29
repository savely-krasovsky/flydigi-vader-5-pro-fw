#include "sdk/btctrler/baseband.h"
#include "sdk/btctrler/radio_test.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include <stdlib.h>
#include <string.h>

void radio_tx_clear(RadioFrame *frame, unsigned slot)
{
    if (!slot)
        frame->tx_control[0] &= ~FRAME_BANK_DONE;
    else
        frame->tx_control[1] &= ~FRAME_BANK_DONE;
}

Baseband baseband;

#pragma data_seg(".classic_rf_data")
struct Page *page = NULL;
struct PageScan *page_scan = NULL;
struct Inquiry *inquiry = NULL;
struct InquiryScan *inquiry_scan = NULL;
struct RandomPage *random_page = NULL;

/* The baseband maintains separate lists for live links and for the
 * packets owned by the radio. Callers hold the controller lock. */
void radio_queue_add(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
}

void radio_queue_join(ListHead *next, ListHead *previous)
{
    list_connect(next, previous);
}

void radio_queue_detach(ListHead *entry)
{
    list_unlink(entry);
}

RadioLink *radio_allocate_link(void)
{
    RadioLink *link = malloc(sizeof *link);
    if (!link)
        return NULL;
    memset(link, 0, sizeof *link);
    unsigned used = 0;
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *other = (RadioLink *)item;
        used |= 1u << other->index;
    }
    for (int index = 0; index < BR_EDR_LINKS; index++) {
        if (!(used & (1u << index))) {
            link->index = index;
            radio_queue_add(&link->entry, &baseband.links);
            return link;
        }
    }
    cpu_assert_debug();
}

void radio_link_control(RadioFrame *frame, unsigned slot, unsigned type)
{
    enum {
        KEPT = FRAME_RX_ENCRYPTION | FRAME_TX_ENCRYPTION | FRAME_TEST_DATA | FRAME_CONTROL_BIT_4
    };
    frame->link_control[slot] = (frame->link_control[slot] & KEPT) | FRAME_ENABLE | type;
}

void radio_enqueue(RadioLink *link, TransmitPacket *packet)
{
    interrupt_lock();
    if (!link || !link->frame) {
        transmit_release(packet);
    } else if (packet) {
        if (packet->llid == ACL_CONTROL) {
            radio_clear_test_data(link);
            radio_queue_add(&packet->queue, &link->control);
        } else {
            radio_queue_add(&packet->queue, &link->user);
        }
    }
    interrupt_unlock();
}
