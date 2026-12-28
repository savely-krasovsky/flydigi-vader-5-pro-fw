#include "bluetooth/baseband.h"
#include "kernel/fault.h"
#include <stdlib.h>
#include <string.h>

void radio_tx_clear(RadioFrame *frame, unsigned slot)
{
    if (!slot)
        frame->tx_control[0] &= ~1u;
    else
        frame->tx_control[1] &= ~1u;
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
    for (;;) {
    }
}
