#include "bluetooth/radio_link.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/discovery.h"
#include "bluetooth/exchange.h"
#include "bluetooth/handoff.h"
#include "bluetooth/lmp.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/radio_frame.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/scan_stop.h"
#include "bluetooth/slots.h"
#include "bluetooth/voice_port.h"
#include "driver/br23.h"
#include <stdlib.h>
#include <string.h>

enum { LINK_ACTIVE = 1 << 4 };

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

static void release_role_switch(RadioLink *link)
{
    if (link->role_switch->page)
        bt_free(link->role_switch->page);
    if (link->role_switch->scan)
        bt_free(link->role_switch->scan);
    bt_free(link->role_switch);
    link->role_switch = NULL;
}

static void release_queues(RadioLink *link)
{
    if (link->rx) {
        receive_release(link->rx);
        link->rx = NULL;
    }
    for (ListHead *item = link->received.next, *next; item != &link->received; item = next) {
        next = item->next;
        radio_queue_join(next, item->previous);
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
    for (ListHead *item = link->control.next, *next; item != &link->control; item = next) {
        next = item->next;
        transmit_release(TRANSMIT_FROM_QUEUE(item));
    }
    for (ListHead *item = link->user.next, *next; item != &link->user; item = next) {
        next = item->next;
        transmit_release(TRANSMIT_FROM_QUEUE(item));
    }
}

void radio_link_release(RadioLink *link)
{
    if (link) {
        baseband.state &= ~LINK_ACTIVE;
        activity_remove(&link->activity);
        radio_frame_release(link->frame);
        interrupt_lock();
        if (!(link->link_flags & LINK_SLAVE))
            radio_release_address(link->frame->mode & 7);
        link->supervision_timeout = 0;
        if (link->esco)
            radio_voice_close(link);
        if (link->afh_timer != UINT8_MAX) {
            slot_timer_release(link->afh_timer);
            link->afh_timer = UINT8_MAX;
        }
        if (link->role_switch)
            release_role_switch(link);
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
        radio_queue_join(link->entry.next, link->entry.previous);
        interrupt_unlock();
        free(link);
        lmp_dump();
    }
    restore_quotas();
}

static void finish_discovery(unsigned role)
{
    radio_stop_random_page();
    if (!lmp_name_pending())
        radio_stop_inquiry();
    radio_stop_inquiry_scan();
    /* The initiator keeps its logical transport address. The responder
     * gives up any local page that was still competing for the radio. */
    if (role == 1) {
        radio_stop_page(true);
        radio_stop_page_scan();
    } else {
        radio_stop_page_scan();
        radio_stop_page(false);
    }
}

void radio_link_clocks(RadioLink *link, uint32_t *adjusted, uint32_t *native)
{
    uint32_t now = classic_clock();
    uint32_t sum = now + frame_clock_offset(link->frame);
    /* A signed offset can carry into either neighboring clock epoch. */
    if ((int32_t)sum < 0)
        sum += CLASSIC_CLOCK_WRAP;
    else if ((int32_t)sum >= CLASSIC_CLOCK_WRAP)
        sum -= CLASSIC_CLOCK_WRAP;
    if (adjusted)
        *adjusted = sum;
    if (native)
        *native = now;
}

void radio_refresh_supervision(RadioLink *link)
{
    link->supervision_start = classic_clock();
}

static void initialize_link(RadioLink *link)
{
    link->state = 2;
    link->acl_enabled = 1;
    link->max_slots = 5;
    link->afh_timer = UINT8_MAX;
    link->mode_flags |= 1;

    RadioActivity *activity = &link->activity;
    activity->kind = RADIO_CONNECTION;
    activity->slots = 200;
    activity->quota = 1;
    activity->priority = 2;
    activity->ops = &connection_ops;
    activity->profile = 1;
    activity->entry.previous = activity->entry.next = &activity->entry;
    link->control.previous = link->control.next = &link->control;
    link->user.previous = link->user.next = &link->user;
    link->received.previous = link->received.next = &link->received;
    memset(link->channel_map, 0xff, sizeof link->channel_map);
}

void radio_open_link(RadioFrame *frame, const FhsInfo *remote, unsigned role, int16_t bit_offset)
{
    RadioLink *link = radio_allocate_link();
    if (!link)
        return;
    initialize_link(link);
    link->link_flags = (link->link_flags & ~LINK_SLAVE) | ((role & 1) << LINK_ROLE_SHIFT);
    link->frame = frame;
    link->last_bit_offset = bit_offset;
    link->page_scan = remote->repetition;
    link->device_class = remote->peer.device_class;
    link->test_connection = 0;
    memcpy(link->address, remote->peer.address, sizeof link->address);
    radio_set_power(link, false, 15);
    link->frequency_samples = 60;
    link->frequency_error = 0;
    link->supervision_start = classic_clock();
    link->supervision_timeout = classic_device.supervision_timeout * 1000u / BT_SLOT_US;
    for (unsigned bank = 0; bank < RADIO_RX_BANKS; ++bank)
        radio_prepare_rx(link, bank);

    finish_discovery(role);
    baseband.state |= LINK_ACTIVE;
    radio_idle_disable();
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *other = (RadioLink *)item;
        if (other->frame && !(other->link_flags & LINK_TWS) && other != link)
            radio_receive_limit(other->index, 70);
    }
    activity_add(&link->activity);
    controller_post_link(link, 2, LINK_OPEN, role);
}

static RadioLink *activity_link(RadioActivity *activity)
{
    return (RadioLink *)((uint8_t *)activity - offsetof(RadioLink, activity));
}

static unsigned resume_connection(RadioActivity *activity)
{
    RadioLink *link = activity_link(activity);
    link->state = 2;
    RadioFrame *frame = link->frame;
    if (frame_clock_offset(frame) & 1)
        radio_frame_select(frame, 1);
    else
        radio_frame_select(frame, 0);
    return 0;
}

static unsigned pause_connection(RadioActivity *activity)
{
    RadioLink *link = activity_link(activity);
    if (!link->test && link->state != 3) {
        link->state = 3;
        radio_frame_suspend(link->frame);
    }
    return 0;
}

const ActivityOps connection_ops = {resume_connection, pause_connection};
