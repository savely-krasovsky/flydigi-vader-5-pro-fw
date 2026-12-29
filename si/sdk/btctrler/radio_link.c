#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/handoff.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/radio_test.h"
#include "sdk/btctrler/scan_stop.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/voice_port.h"
#include "driver/br23.h"
#include <stdlib.h>
#include <string.h>

/* In percent of the receive pool: the other links while a new one is set up. */
enum { QUOTA_FULL = 100, QUOTA_SHARED = 70 };

enum { CONNECTION_SLOTS = 200, CONNECTION_PRIORITY = 2, MAX_PACKET_SLOTS = 5 };

void radio_receive_limit(unsigned index, uint8_t percent)
{
    receive_limit((uint8_t)index, percent);
}

static void restore_quotas(void)
{
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *link = (RadioLink *)item;
        if (link->frame)
            radio_receive_limit(link->index, QUOTA_FULL);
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
        baseband.state &= ~BASEBAND_CONNECTED;
        activity_remove(&link->activity);
        radio_frame_release(link->frame);
        interrupt_lock();
        if (!(link->link_flags & LINK_SLAVE))
            radio_release_address(link->frame->mode & FRAME_LT_ADDRESS);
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
            link->test->scenario = TEST_OFF;
            radio_test_configure(link);
            BT_TEST_PATTERN &= ~PATTERN_ENABLE;
            BT_CONTROL &= ~CONTROL_TEST_TRANSMIT;
            BT_CONTROL &= ~CONTROL_FIXED_FREQUENCY;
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
    if (role == LINK_ROLE_SLAVE) {
        radio_stop_page(true);
        radio_stop_page_scan();
    } else {
        radio_stop_page_scan();
        radio_stop_page(false);
    }
}

void radio_refresh_supervision(RadioLink *link)
{
    link->supervision_start = classic_clock();
}

static void initialize_link(RadioLink *link)
{
    link->state = TURN_ACTIVE;
    link->acl_enabled = 1;
    link->max_slots = MAX_PACKET_SLOTS;
    link->afh_timer = UINT8_MAX;
    link->mode_flags |= MODE_AWAKE;

    RadioActivity *activity = &link->activity;
    activity_init(activity, RADIO_CONNECTION, CONNECTION_SLOTS, CONNECTION_PRIORITY,
                  &connection_ops);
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
    radio_set_power(link, false, RADIO_FULL_POWER);
    link->frequency_samples = FREQUENCY_SAMPLES;
    link->frequency_error = 0;
    link->supervision_start = classic_clock();
    link->supervision_timeout = classic_device.supervision_timeout * 1000u / BT_SLOT_US;
    for (unsigned bank = 0; bank < RADIO_RX_BANKS; ++bank)
        radio_prepare_rx(link, bank);

    finish_discovery(role);
    baseband.state |= BASEBAND_CONNECTED;
    radio_idle_disable();
    for (ListHead *item = baseband.links.next; item != &baseband.links; item = item->next) {
        RadioLink *other = (RadioLink *)item;
        if (other->frame && !(other->link_flags & LINK_TWS) && other != link)
            radio_receive_limit(other->index, QUOTA_SHARED);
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
    link->state = TURN_ACTIVE;
    RadioFrame *frame = link->frame;
    radio_frame_select(frame, frame_clock_offset(frame) & 1 ? SLOTS_ODD : SLOTS_EVEN);
    return 0;
}

static unsigned pause_connection(RadioActivity *activity)
{
    RadioLink *link = activity_link(activity);
    if (!link->test && link->state != TURN_PAUSED) {
        link->state = TURN_PAUSED;
        radio_frame_suspend(link->frame);
    }
    return 0;
}

const ActivityOps connection_ops = {resume_connection, pause_connection};
