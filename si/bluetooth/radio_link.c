#include "bluetooth/radio_link.h"
#include "bluetooth/discovery.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/voice.h"
#include "driver/br23.h"
#include "system/heap.h"
#include <stdlib.h>

void radio_receive_limit(unsigned index, uint8_t percent)
{
    receive_limit((uint8_t)index, percent);
}

static void restore_quotas(void)
{
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *link = (RadioLink *)item;
        if (link->frame)
            radio_receive_limit(link->index, 100);
    }
}

static void release_role_switch(RadioRoleSwitch *change)
{
    if (change->page)
        bt_free(change->page);
    if (change->scan)
        bt_free(change->scan);
    bt_free(change);
}

static void release_queues(RadioLink *link)
{
    if (link->rx) {
        receive_release(link->rx);
        link->rx = NULL;
    }
    while (link->received.next != &link->received) {
        ListHead *item = link->received.next;
        list_join(item->next, item->previous);
        receive_release((ReceivePacket *)item);
    }

    /* Retransmission can leave both DMA descriptors on the same packet. */
    if (link->tx[0]) {
        transmit_release(link->tx[0]);
        if (link->tx[1] == link->tx[0])
            link->tx[1] = NULL;
        link->tx[0] = NULL;
    }
    if (link->tx[1])
        transmit_release(link->tx[1]);
    link->tx[1] = NULL;
    while (link->control.next != &link->control)
        transmit_release(transmit_front(&link->control));
    while (link->user.next != &link->user)
        transmit_release(transmit_front(&link->user));
}

void radio_link_release(RadioLink *link)
{
    enum { LINK_ACTIVE = 1 << 4, SLAVE = 1 << 3 };
    if (link) {
        baseband.state &= ~LINK_ACTIVE;
        activity_remove(&link->activity);
        radio_frame_release(link->frame);
        interrupt_lock();
        if (!(link->link_flags & SLAVE))
            radio_release_address(link->frame->mode & 7);
        link->supervision_timeout = 0;
        if (link->esco)
            radio_voice_close(link);
        if (link->afh_timer != UINT8_MAX) {
            slot_timer_release(link->afh_timer);
            link->afh_timer = UINT8_MAX;
        }
        if (link->role_switch) {
            release_role_switch(link->role_switch);
            link->role_switch = NULL;
        }
        if (link->test && link->frame) {
            link->test->scenario = UINT8_MAX;
            radio_test_configure(link);
            BT_TEST_PATTERN &= ~1u;
            BT_CONTROL &= ~(1u << 19);
            BT_CONTROL &= ~(1u << 16);
            link->test = NULL;
        }
        link->frame = NULL;
        radio_idle_enable();
        release_queues(link);
        list_join(link->entry.next, link->entry.previous);
        interrupt_unlock();
        free(link);
        lmp_dump();
    }
    restore_quotas();
}
