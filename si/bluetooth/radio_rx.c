#include "bluetooth/acl_receive.h"
#include "bluetooth/afh.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/radio_tx.h"
#include "bluetooth/rx_banks.h"
#include "bluetooth/sniff.h"
#include "bluetooth/sniff_schedule.h"
#include "bluetooth/sniff_window.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

enum {
    VALID_PACKET = 0x8f,
    SYNC_RECEIVED = 2,
    L2CAP_HEADER = 4,
    FRAME_LIMIT = 2048,
    CLOCK_SAMPLES = 60,
};

static const uint16_t power_intervals[] = {10, 100, 1000, 5000};
const int8_t gain_offset[] = {-9, -7, -5, -3, -1, 1,  3,  10, 12, 14, 16, 18, 20, 22, 24, 26, 28,
                              30, 32, 34, 34, 36, 38, 37, 39, 41, 43, 45, 47, 49, 50, 53, 55};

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

static inline void request_power(RadioLink *link, unsigned direction, uint8_t decreases)
{
    RadioPowerControl *power = &link->power_control;
    unsigned limit = direction == POWER_DECREASE ? LINK_POWER_MINIMUM : LINK_POWER_MAXIMUM;
    uint8_t flags = power->flags;
    if (flags & (LINK_POWER_PENDING | limit))
        return;
    flags |= LINK_POWER_PENDING;
    power->flags = flags;
    uint8_t *count = direction == POWER_DECREASE ? &power->decreases : &power->increases;
    uint8_t attempts = direction == POWER_DECREASE ? decreases : power->increases;
    /* The first three retry intervals last six requests each. */
    unsigned interval = attempts < 6 ? 0 : attempts < 12 ? 1 : attempts < 18 ? 2 : 3;
    if (attempts < 18)
        *count = attempts + 1;
    power->flags = (flags & ~LINK_POWER_INTERVAL) | interval << 3;
    controller_post_link(link, 2, LINK_POWER_REQUEST, direction);
    if (direction == POWER_DECREASE) {
        power->increases = 0;
        power->flags &= ~LINK_POWER_MAXIMUM;
    } else {
        power->decreases = 0;
        power->flags &= ~LINK_POWER_MINIMUM;
    }
}

static void power_control(RadioLink *link)
{
    RadioSettings *settings = &link->frame->primary;
    (void)settings->rssi[3];
    int8_t level = radio_rssi(settings->rssi[2]);
    unsigned direction = level < -19 ? POWER_INCREASE : level >= 0 ? POWER_DECREASE : 0;
    RadioPowerControl *power = &link->power_control;
    uint8_t decreases = power->decreases;
    bool reversed = (decreases && direction == POWER_INCREASE) ||
                    (direction == POWER_DECREASE && power->increases);
    unsigned interval =
        reversed ? power_intervals[0] : power_intervals[(power->flags & LINK_POWER_INTERVAL) >> 3];
    if (++power->samples > interval) {
        power->samples = 0;
        if (direction == POWER_INCREASE)
            request_power(link, POWER_INCREASE, decreases);
        else if (direction == POWER_DECREASE)
            request_power(link, POWER_DECREASE, decreases);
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
        /* Read the instant most significant byte first, before sampling
         * the enable flag. The reporting frame owns this command. */
        uint32_t instant = (uint32_t)data[4] << 24 | data[3] << 16 | data[2] << 8 | data[1];
        afh_schedule(link, instant, data[5], data + 6);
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

static inline void queue_received(RadioLink *link, ReceivePacket *packet)
{
    receive_enqueue(&link->received, packet);
    controller_post_link(link, 1, LINK_PACKET_RECEIVED);
}

/* A completed ACL bank and a saved partial packet both start with
 * the little-endian L2CAP payload length. Read its high octet first. */
static inline unsigned l2cap_size(const uint8_t *data)
{
    return (data[1] << 8 | data[0]) + L2CAP_HEADER;
}

static void continuation(RadioLink *link, RadioFrame *frame, unsigned bank, const uint8_t *data,
                         unsigned length)
{
    ReceivePacket *packet = link->rx;
    if (packet) {
        unsigned total = l2cap_size(packet->data);
        if (packet->length + length <= total) {
            memcpy(packet->data + packet->length, data, length);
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
    /* The frame can change after the completed buffer is published.
     * Keep the sampled payload, then take its rearm descriptor. */
    const volatile RadioLink *active = link;
    const uint8_t *data = active->rx_buffer[bank];
    RadioFrame *frame = active->frame;
    if (llid != ACL_CONTROL && llid != ACL_START) {
        continuation(link, frame, bank, data, length);
        return;
    }

    unsigned mask = 1u << bank;
    unsigned capacity = length;
    ReceivePacket *packet;
    if (llid == ACL_START && !link->discard_acl) {
        if (link->rx) {
            receive_release(link->rx);
            link->rx = NULL;
        }
        capacity = l2cap_size(data);
        if (capacity >= FRAME_LIMIT) {
            radio_enable_rx(frame, bank);
            link->rx_state &= ~mask;
            link->rx_pending &= ~mask;
            return;
        }
        packet = receive_alloc(link->index, capacity);
        if (length < capacity)
            link->rx = packet;
    } else {
        packet = receive_alloc(llid == ACL_START ? 0 : link->index, length);
    }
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

void radio_process_rx(RadioLink *link, RadioFrame *frame, unsigned first,
                      const RadioRxSnapshot *pending, unsigned slot)
{
    RadioRxSnapshot ready = *pending;
    bool updated = false;
    unsigned bank = UINT8_MAX;
    for (;;) {
        /* Rearming a stalled bank leaves its snapshot in place.
         * Selection must stop before decoding that same bank again. */
        unsigned previous = bank;
        bank = radio_rx_select(ready, first, previous);
        if (bank == previous)
            break;
        unsigned mask = 1u << bank;
        if ((link->rx_state & mask) && !(link->rx_pending & mask)) {
            if (link->rx_blocked)
                break;
            radio_enable_rx(link->frame, bank);
            link->rx_state &= ~mask;
            continue;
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
        if (!radio_rx_advance(&ready, bank))
            break;
    }
}
