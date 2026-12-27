#include "bluetooth/acl_receive.h"
#include "bluetooth/afh.h"
#include "bluetooth/bytes.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/radio_switch.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/radio_tx.h"
#include "bluetooth/sniff.h"
#include "bluetooth/sniff_schedule.h"
#include "bluetooth/sniff_window.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

enum {
    RX_BUSY = 2,
    VALID_PACKET = 0x8f,
    SYNC_RECEIVED = 2,
    L2CAP_HEADER = 4,
    FRAME_LIMIT = 2048,
    CLOCK_SAMPLES = 60,
    LIMIT_LOW = 1,
    LIMIT_HIGH = 2,
    REQUEST_PENDING = 4,
    POWER_INTERVAL = 0x78,
    POWER_DECREASE = 1,
    POWER_INCREASE = 2
};

static const uint16_t power_intervals[] = {10, 100, 1000, 5000};
const int8_t gain_offset[] = {-9, -7, -5, -3, -1, 1,  3,  10, 12, 14, 16, 18, 20, 22, 24, 26, 28,
                              30, 32, 34, 34, 36, 38, 37, 39, 41, 43, 45, 47, 49, 50, 53, 55};

volatile uint8_t classic_rx_resumed;

/* The HCI header is embedded in the receive packet. Only the radio
 * interrupt may restart a blocked receive slot after the host lets go. */
void classic_release_acl(uint8_t *data)
{
    if (!data)
        return;
    interrupt_lock();
    receive_release((ReceivePacket *)(data - offsetof(ReceivePacket, hci)));
    interrupt_unlock();
    classic_rx_resumed = 1;
}

void radio_block_rx(RadioLink *link)
{
    link->rx_blocked = 1;
}

void radio_resume_rx(RadioLink *link)
{
    interrupt_lock();
    link->rx_blocked = 0;
    if (!link->test)
        radio_drain_rx(link, 0);
    interrupt_unlock();
}

static void track_clock(RadioLink *link)
{
    /* Apply the correction to the descriptor that owned the sample.
     * The subsequent RSSI decision observes the current descriptor. */
    RadioFrame *frame = link->frame;
    link->frequency_error += BT_FREQUENCY_ERROR;
    if (link->frequency_samples <= CLOCK_SAMPLES && !--link->frequency_samples) {
        link->frequency_error /= CLOCK_SAMPLES;
        int32_t scaled = (0u - (uint16_t)link->frequency_error) << 20;
        frame->primary.pll = scaled / 24000;
    }
}

static void request_power(RadioLink *link, unsigned direction, uint8_t decreases)
{
    unsigned limit = direction == POWER_DECREASE ? LIMIT_LOW : LIMIT_HIGH;
    uint8_t flags = link->power_limits;
    if (flags & (REQUEST_PENDING | limit))
        return;
    flags |= REQUEST_PENDING;
    link->power_limits = flags;
    uint8_t *count = direction == POWER_DECREASE ? &link->decreases : &link->increases;
    uint8_t attempts = direction == POWER_DECREASE ? decreases : link->increases;
    unsigned interval = attempts / 6;
    if (interval < 3)
        *count = attempts + 1;
    else
        interval = 3;
    link->power_limits = (flags & ~POWER_INTERVAL) | interval << 3;
    controller_post_link(link, 2, LINK_POWER_REQUEST, direction);
    if (direction == POWER_DECREASE) {
        link->increases = 0;
        link->power_limits &= ~LIMIT_HIGH;
    } else {
        link->decreases = 0;
        link->power_limits &= ~LIMIT_LOW;
    }
}

static void power_control(RadioLink *link)
{
    RadioSettings *settings = &link->frame->primary;
    (void)settings->rssi[3];
    unsigned reading = settings->rssi[2];
    int level = radio_rssi(reading);
    unsigned direction = level < -19 ? POWER_INCREASE : level >= 0 ? POWER_DECREASE : 0;
    uint8_t decreases = link->decreases;
    bool reversed = (decreases && direction == POWER_INCREASE) ||
                    (direction == POWER_DECREASE && link->increases);
    unsigned interval = reversed ? 0 : (link->power_limits & POWER_INTERVAL) >> 3;
    if (++link->power_samples > power_intervals[interval]) {
        link->power_samples = 0;
        if (direction)
            request_power(link, direction, decreases);
    }
}

static void update_link(RadioLink *link)
{
    /* A role switch can complete while the receiver samples clock error.
     * Recheck the role before taking a power sample as master. */
    const volatile RadioLink *active = link;
    uint8_t mode = link->mode_flags;
    if ((mode & 1) && (active->link_flags & LINK_SLAVE)) {
        if (mode & 8)
            link->extra_window = baseband.window->normal.initial;
        link->window_count = 0;
        radio_sync_rx(link);
    }
    if ((active->link_flags & (LINK_TWS | LINK_SLAVE)) != LINK_TWS)
        track_clock(link);
    if (!active->test_connection && !active->test && !(active->link_flags & LINK_SLAVE))
        power_control(link);
    link->mode_flags &= ~8u;
}

static bool consume_control(RadioLink *link, RadioFrame *frame, unsigned bank)
{
    const uint8_t *data = link->rx_buffer[bank];
    /* The transaction ID shares the opcode byte. Retain the same sample
     * across the connection lookup. */
    uint8_t header = data[0];
    unsigned opcode = header & 0xfe;
    if (opcode == LMP_SET_AFH) {
        /* The AFH command belongs to the frame that reported the packet. */
        afh_schedule(link, bt_read32(data, 1), data[5], data + 6);
        radio_enable_rx(frame, bank);
        return true;
    }
    if (link->link_flags & LINK_TWS)
        return false;
    LmpConnection *connection = lmp_find(link);
    if (!connection)
        return false;
    if (opcode == LMP_UNSNIFF_REQUEST) {
        connection->transaction = header & 1;
        sniff_peer_exit(connection);
    } else if (opcode == LMP_ACCEPTED && data[1] == (LMP_UNSNIFF_REQUEST >> 1)) {
        connection->transaction = header & 1;
        sniff_stopped(connection);
    } else {
        return false;
    }
    radio_enable_rx(link->frame, bank);
    return true;
}

static void queue_received(RadioLink *link, ReceivePacket *packet)
{
    receive_enqueue(&link->received, packet);
    controller_post_link(link, 1, LINK_PACKET_RECEIVED);
}

static void continuation(RadioLink *link, RadioFrame *frame, unsigned bank, unsigned length)
{
    ReceivePacket *packet = link->rx;
    if (packet) {
        unsigned total = bt_read16(packet->data, 0) + L2CAP_HEADER;
        if (packet->length + length <= total) {
            memcpy(packet->data + packet->length, link->rx_buffer[bank], length);
            radio_enable_rx(frame, bank);
            packet->length += length;
            if (packet->length >= total) {
                link->rx = NULL;
                queue_received(link, packet);
            }
            return;
        }
        receive_release(packet);
        link->rx = NULL;
    }
    radio_enable_rx(frame, bank);
}

static void receive_bank(RadioLink *link, uint8_t bank, unsigned llid, uint16_t length)
{
    const uint8_t *data = link->rx_buffer[bank];
    /* Keep the descriptor alongside the data pointer across allocation. */
    RadioFrame *frame = link->frame;
    if (llid != ACL_CONTROL && llid != ACL_START) {
        continuation(link, frame, bank, length);
        return;
    }

    unsigned mask = 1u << bank;
    unsigned capacity = length;
    bool discard = llid == ACL_START && link->discard_acl;
    if (llid == ACL_START && !discard) {
        if (link->rx) {
            receive_release(link->rx);
            link->rx = NULL;
        }
        capacity = bt_read16(data, 0) + L2CAP_HEADER;
        if (capacity >= FRAME_LIMIT) {
            radio_enable_rx(frame, bank);
            link->rx_state &= ~mask;
            link->rx_pending &= ~mask;
            return;
        }
    }
    ReceivePacket *packet = receive_alloc(discard ? 0 : link->index, capacity);
    if (length < capacity)
        link->rx = packet;
    if (!packet) {
        link->rx_pending |= mask;
        link->rx_state |= mask;
        if (!classic_rx_resumed) {
            cpu_assert_debug();
            for (;;) {
            }
        }
        return;
    }
    packet->length = length;
    packet->llid = llid;
    memcpy(packet->data, data, length);
    if (link->rx_blocked)
        link->rx_state |= mask;
    else {
        radio_enable_rx(frame, bank);
        link->rx_state &= ~mask;
    }
    link->rx_pending &= ~mask;
    if (length >= capacity)
        queue_received(link, packet);
}

static void bad_status(RadioLink *link, unsigned status)
{
    if ((status & 0x22) == SYNC_RECEIVED || link->sequence_error == UINT8_MAX)
        return;
    if (++link->sequence_error >= 7) {
        link->sequence_error = 0;
        if (radio_set_power(link, true, 1) == 2)
            link->sequence_error = UINT8_MAX;
    }
}

void radio_drain_rx(RadioLink *link, unsigned slot)
{
    if (link->link_flags & RX_BUSY)
        return;
    RadioFrame *frame = link->frame;
    link->link_flags |= RX_BUSY;
    interrupt_lock();
    unsigned first = frame->rx_toggle & 1;
    uint8_t ready[] = {frame->rx_control[0], frame->rx_control[1]};
    if (first != (frame->rx_toggle & 1)) {
        link->link_flags &= ~RX_BUSY;
        interrupt_unlock();
        return;
    }
    interrupt_unlock();
    bool updated = false;
    for (unsigned i = 0; i < 2; i++) {
        unsigned bank = first ^ i;
        unsigned mask = 1u << bank;
        if (!(ready[bank] & 1))
            continue;
        if ((link->rx_state & mask) && !(link->rx_pending & mask)) {
            if (!link->rx_blocked) {
                radio_enable_rx(link->frame, bank);
                link->rx_state &= ~mask;
            }
            break;
        }
        radio_link_enable(frame, bank, false);
        unsigned status = frame->rx_status[bank];
        unsigned header = frame->rx_header[bank];
        if (slot)
            radio_fill_tx(link);
        unsigned flags = status >> 8;
        if (slot == 1 && !updated && (flags & SYNC_RECEIVED)) {
            update_link(link);
            updated = true;
        }
        if (flags != VALID_PACKET) {
            bad_status(link, flags);
            radio_enable_rx(frame, bank);
        } else {
            unsigned type = status & 15;
            unsigned length = (header >> 3) & 1023;
            unsigned llid = header & 3;
            if (type < 3 || type == 9 || !length)
                radio_enable_rx(frame, bank);
            else if (llid != ACL_CONTROL || !consume_control(link, frame, bank))
                receive_bank(link, bank, llid, length);
            if (slot)
                link->supervision_start = classic_clock();
            link->sequence_error = 0;
        }
        if (link->rx_pending & mask)
            break;
    }
    link->link_flags &= ~RX_BUSY;
}

#pragma code_seg(".text.classic_rf_code.receive")

void radio_receive_frame(RadioFrame *frame)
{
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (link->frame != frame)
            continue;
        if (link->role_switch)
            radio_role_received(link);
        else if (link->test)
            radio_test_receive(link);
        else
            radio_drain_rx(link, 1);
    }
}
