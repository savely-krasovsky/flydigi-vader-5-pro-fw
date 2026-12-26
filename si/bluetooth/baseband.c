#include "bluetooth/baseband.h"
#include "bluetooth/access_code.h"
#include "system/fault.h"
#include <stdlib.h>
#include <string.h>

void radio_tx_prepare(RadioFrame *frame, unsigned slot, const void *payload, unsigned length,
                      unsigned llid, unsigned type)
{
    radio_tx_pointer(frame, slot, payload);
    frame->tx_header[slot] = (length << 3) | 4 | llid;
    radio_link_control(frame, slot, type);
}

void radio_tx_clear(RadioFrame *frame, unsigned slot)
{
    if (!slot)
        frame->tx_control[0] &= ~1u;
    else
        frame->tx_control[1] &= ~1u;
}

Baseband baseband;
struct PageScan *page_scan;
struct InquiryScan *inquiry_scan;
struct Page *page;
struct Inquiry *inquiry;
struct RandomPage *random_page;

int classic_all_sniff(void)
{
    enum { SNIFF = 1 << 1 };
    if (page || inquiry)
        return 0;
    uint8_t active = 0, sleeping = 0;
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (!link->frame)
            continue;
        sleeping += !!(link->mode_flags & SNIFF);
        ++active;
    }
    return active == sleeping && active;
}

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
