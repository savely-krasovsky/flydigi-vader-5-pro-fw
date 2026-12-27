#include "bluetooth/le_control.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_timing.h"
#include "driver/br23.h"
#include <stdarg.h>
#include <string.h>

enum { ANCHOR_VALID = 1 << 15, SLOT_US = 625, INTERVAL_US = 1250, WINDOW_LEAD = 50 };
enum { OFFSET = 4, HOP = 6, PERIOD_LOW = 1, PERIOD_HIGH = 15 };

LeRadio *le_current_radio;

void le_set_period(LeSlot *slot, int duration, unsigned enable)
{
    /* The anchor port takes a signed slot count, split after division. */
    int period = duration / SLOT_US;
    le_anchor_write(slot, PERIOD_LOW, (uint16_t)period);
    le_anchor_write(slot, PERIOD_HIGH, (enable << 15) | (period >> 16));
}

void le_set_hop(LeSlot *slot, unsigned hop)
{
    le_anchor_write(slot, HOP, hop | ANCHOR_VALID);
}

void le_set_offset(LeSlot *slot, unsigned slots)
{
    if (slots)
        le_anchor_write(slot, OFFSET, ANCHOR_VALID | slots);
    else
        le_anchor_write(slot, OFFSET, 0);
}

static void set_address(volatile uint16_t words[3], const uint8_t address[6])
{
    for (unsigned i = 0; i < 3; ++i)
        words[i] = address[i * 2] | address[i * 2 + 1] << 8;
}

void le_peer_address(LeRadio *radio, unsigned kind, const uint8_t address[6])
{
    radio->peer.kind = kind != 0;
    memcpy(radio->peer.address, address, 6);
    radio->frame.target[0] = address[0] | address[1] << 8;
    radio->frame.target[1] = address[2] | address[3] << 8;
    radio->frame.target[2] = address[4] | address[5] << 8;
}

static void set_local(LeRadio *radio, unsigned kind, const uint8_t *address, bool replace)
{
    enum { USE_LOCAL = 8 };
    if (replace)
        radio->frame.format &= ~USE_LOCAL;
    else
        radio->frame.format |= USE_LOCAL;
    radio->local.kind = kind != 0;
    memcpy(radio->local.address, address, 6);
    if (replace) {
        uint8_t *base = (uint8_t *)&le_controller.exchange;
        memcpy(base + radio->frame.tx0_pointer, address, 6);
        memcpy(base + radio->frame.tx1_pointer, address, 6);
    } else {
        set_address(radio->frame.local, address);
    }
}

/* When a connection starts in the last three slots of the 11-bit
 * advertising clock, move the first anchor past the rollover. */
void le_schedule_wrap(unsigned clock, unsigned bits, LeSlot *slot, const LeParameters *parameters)
{
    while (bits >= 424) {
        clock = le_clock(slot);
        bits = (uint16_t)LE_PORT->bit_count;
    }
    le_anchor_write(slot, OFFSET, le_anchor_read(slot, OFFSET) & 0x7fff);
    unsigned first = parameters->window_offset * 2;
    bool skip = first <= 2046 - clock;
    if (skip)
        first += parameters->interval * 2;
    unsigned start = first + clock - 2047;
    le_anchor_write(slot, 0, start);
    le_anchor_write(slot, 14, (start >> 16) | ANCHOR_VALID);
    if (skip) {
        le_set_interval(slot, 1);
        unsigned hop = parameters->hop_and_accuracy & 31;
        le_set_hop(slot, hop << 8 | hop << 1);
    }
}

static void start_peripheral(LeSlot *slot, const LeParameters *parameters)
{
    unsigned clock = le_clock(slot);
    unsigned bits = LE_PORT->bit_count;
    if (clock < 2045 || clock > 2047) {
        unsigned offset = parameters->window_offset;
        le_set_offset(slot, offset ? offset * 2 - 1 : 0);
        clock = le_clock(slot);
        bits = LE_PORT->bit_count;
        if (clock < 2045 || clock > 2047)
            return;
    }
    le_schedule_wrap(clock, (uint16_t)bits, slot, parameters);
}

static void enter_connection(LeSlot *slot, const LeParameters *parameters)
{
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    le_current_radio = radio;
    le_set_priority(radio, 28);
    frame->anchor = ANCHOR_VALID;
    frame->tx_toggle &= ~2;
    frame->rx_toggle = 0;
    frame->access_address[0] = bt_read16(parameters->access, 0);
    frame->access_address[1] = bt_read16(parameters->access, 2);
    frame->crc[0] = bt_read16(parameters->crc, 0);
    frame->crc[1] = parameters->crc[2];
    frame->options |= 4;
    frame->options &= ~(1 << 9);
    frame->options |= 0x1c00;
    frame->interframe = (frame->interframe & ~0x30) | 0x10;
    frame->tx_control[0] |= 1;
    frame->tx_control[1] |= 1;
    if (!slot->phy[2])
        frame->anchor |= 4;

    radio->instant_valid = 0;
    if (radio->state == 3) {
        le_set_instant(slot, 0);
        radio->instant_valid = 0;
        le_set_offset(slot, 0);
        le_schedule(slot, parameters->window_offset * 2 + 4);
        le_set_mode(slot, LE_CENTRAL, 0, parameters->latency);
    } else {
        le_set_mode(slot, LE_PERIPHERAL, !!parameters->latency, parameters->latency);
        le_set_widening(radio, parameters->widening);
        radio->hold = 6;
    }
    le_clear_timeout(slot);
    if (radio->state == LE_CENTRAL)
        le_set_interval(slot, 0);
    le_set_window(radio, WINDOW_LEAD, (parameters->window + 1) * INTERVAL_US);
    le_set_period(slot, parameters->interval * INTERVAL_US, 1);
    le_set_channels(radio, parameters->channels);
    unsigned hop = parameters->hop_and_accuracy & 31;
    le_set_hop(slot, hop << 8 | hop);
    if (radio->state != LE_CENTRAL)
        start_peripheral(slot, parameters);
}

static void update_connection(LeSlot *slot, const LeParameters *parameters)
{
    LeRadio *radio = slot->radio;
    unsigned duration = parameters->window * INTERVAL_US + SLOT_US;
    unsigned offset = parameters->window_offset * 2;
    if (radio->state == LE_CENTRAL) {
        le_set_window(radio, WINDOW_LEAD, duration);
        le_set_mode(slot, LE_CENTRAL, 0, parameters->latency);
    } else {
        le_set_window(radio, WINDOW_LEAD, duration + parameters->widening_offset);
        le_set_mode(slot, LE_PERIPHERAL, !!parameters->latency, parameters->latency);
        le_set_widening(radio, parameters->widening);
        if (offset)
            --offset;
    }
    le_set_offset(slot, offset);
    le_set_period(slot, parameters->interval * INTERVAL_US, 1);
}

void le_control(LeSlot *slot, LeControl command, ...)
{
    va_list args;
    va_start(args, command);
    LeRadio *radio = slot->radio;
    switch (command) {
        case LE_SET_IV:
            memcpy(radio->iv, va_arg(args, const uint8_t *), sizeof radio->iv);
            break;
        case LE_SET_KEY:
            memcpy(radio->session_key, va_arg(args, const uint8_t *), sizeof radio->session_key);
            break;
        case LE_SET_LOCAL:
        case LE_REPLACE_ADDRESS: {
            unsigned kind = va_arg(args, unsigned);
            set_local(radio, (uint8_t)kind, va_arg(args, const uint8_t *),
                      command == LE_REPLACE_ADDRESS);
            break;
        }
        case LE_SET_PEER: {
            unsigned kind = va_arg(args, unsigned);
            le_peer_address(radio, (uint8_t)kind, va_arg(args, const uint8_t *));
            break;
        }
        case LE_SET_INSTANT:
            le_set_instant(slot, va_arg(args, unsigned));
            le_set_priority(radio, 30);
            break;
        case LE_SET_WINDOW: {
            unsigned lead = va_arg(args, unsigned);
            le_set_window(radio, lead, va_arg(args, uint32_t));
            break;
        }
        case LE_ENTER_CONNECTION:
            enter_connection(slot, va_arg(args, const LeParameters *));
            break;
        case LE_UPDATE_CONNECTION:
            update_connection(slot, va_arg(args, const LeParameters *));
            break;
        case LE_SET_CHANNELS:
            le_set_channels(radio, va_arg(args, const uint8_t *));
            break;
        case LE_SET_FILTER_ADDRESS: {
            uint8_t kind = va_arg(args, unsigned);
            LeFrame *frame = &radio->frame;
            frame->filter = (frame->filter & 0x7e) | (kind ? 0x100 : 0) | 1;
            frame->filter |= 16;
            set_address(frame->whitelist, va_arg(args, const uint8_t *));
            frame->options &= ~8;
            break;
        }
        case LE_TX_ENCRYPTION:
            radio->tx_enabled = va_arg(args, unsigned);
            if (!radio->tx_enabled)
                radio->tx_counter = radio->tx_counter_high = 0;
            break;
        case LE_RX_ENCRYPTION:
            radio->rx_enabled = va_arg(args, unsigned);
            if (!radio->rx_enabled)
                radio->rx_counter = radio->rx_counter_high = 0;
            break;
        case LE_ACCEPT_REQUEST:
        case LE_SET_RX_LENGTH:
            /* No register operation for this command on BR23. */
            break;
        case LE_SET_TX_LENGTH:
            radio->tx_limit = va_arg(args, unsigned);
            break;
        case LE_BLOCK_DATA:
            radio->block_data = va_arg(args, unsigned);
            break;
        case LE_BLOCK_CONTROL:
            radio->block_control = va_arg(args, unsigned);
            break;
        case LE_RX_EMPTY:
            *va_arg(args, unsigned *) = radio->received.next == &radio->received;
            break;
        case LE_TRIGGER: {
            unsigned event = va_arg(args, unsigned);
            if (LE_CONTROL)
                LE_PORT->event_trigger = (uint16_t)event << 8 | 1;
            break;
        }
        case LE_LOAD_ADV_DATA:
        case LE_LOAD_SCAN_RESPONSE: {
            const uint8_t *data = va_arg(args, const uint8_t *);
            uint8_t length = *data++;
            if (command == LE_LOAD_ADV_DATA) {
                memcpy(radio->adv_data, data, length);
                radio->adv_length = length;
            } else {
                memcpy(radio->scan_response, data, length);
                radio->scan_length = length;
            }
            radio->flush = 1;
            break;
        }
        case LE_SET_HOLD:
            radio->hold = va_arg(args, unsigned);
            break;
    }
    va_end(args);
}
