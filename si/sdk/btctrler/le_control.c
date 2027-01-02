#include "btctrler/le_control.h"
#include "base/state.h"
#include "btctrler/bytes.h"
#include "btctrler/le_rx.h"
#include "btctrler/le_timing.h"
#include "btctrler/radio_sleep.h"
#include "driver/br23.h"
#include <stdarg.h>
#include <string.h>

enum { INTERVAL_US = 1250, WINDOW_LEAD_US = 50 };
enum { USE_LOCAL = 1 << 3 };

/* The advertising clock has 11 bits. */
enum { LAST_ADV_SLOT = 2047 };

MODULE_STATE LeRadio *le_current_radio;

void le_set_offset(LeSlot *slot, unsigned slots)
{
    if (slots)
        le_anchor_write(slot, ANCHOR_OFFSET, ANCHOR_VALID | slots);
    else
        le_anchor_write(slot, ANCHOR_OFFSET, 0);
}

static void set_local(LeRadio *radio, uint8_t kind, const uint8_t *address)
{
    volatile LeFrame *frame = &radio->frame;
    frame->format |= USE_LOCAL;
    radio->local.kind = kind != 0;
    memcpy(radio->local.address, address, sizeof radio->local.address);
    frame->local[0] = address[0] | address[1] << 8;
    frame->local[1] = address[2] | address[3] << 8;
    frame->local[2] = address[4] | address[5] << 8;
}

static void replace_address(LeRadio *radio, uint8_t kind, const uint8_t *address)
{
    volatile LeFrame *frame = &radio->frame;
    frame->format &= ~USE_LOCAL;
    radio->local.kind = kind != 0;
    memcpy(radio->local.address, address, sizeof radio->local.address);
    uint8_t *base = (uint8_t *)&le_controller.exchange;
    memcpy(base + frame->tx0_pointer, address, sizeof radio->local.address);
    memcpy(base + frame->tx1_pointer, address, sizeof radio->local.address);
}

static void set_filter_address(LeRadio *radio, uint8_t kind, const uint8_t *address)
{
    volatile LeFrame *frame = &radio->frame;
    frame->filter = (frame->filter & 0x7e) | (kind ? LE_FILTER_RANDOM : 0) | LE_FILTER_ADDRESS;
    frame->filter |= LE_FILTER_CONNECTION;
    frame->whitelist[0] = address[0] | address[1] << 8;
    frame->whitelist[1] = address[2] | address[3] << 8;
    frame->whitelist[2] = address[4] | address[5] << 8;
    frame->options &= ~8;
}

static bool near_wrap(unsigned clock)
{
    return clock >= LAST_ADV_SLOT - 2 && clock <= LAST_ADV_SLOT;
}

static void start_peripheral(LeSlot *slot, const LeParameters *parameters)
{
    unsigned clock = le_clock(slot);
    unsigned bits = LE_PORT->bit_count;
    if (near_wrap(clock)) {
        le_schedule_wrap(clock, (uint16_t)bits, slot, parameters);
        return;
    }
    unsigned offset = parameters->window_offset;
    le_set_offset(slot, offset ? offset * 2 - 1 : 0);
    clock = le_clock(slot);
    bits = LE_PORT->bit_count;
    if (near_wrap(clock))
        le_schedule_wrap(clock, (uint16_t)bits, slot, parameters);
}

static void enter_connection(LeSlot *slot, const LeParameters *parameters)
{
    /* Stay awake for the first events of a connection. */
    enum { START_EVENTS = 6 };
    LeRadio *radio = slot->radio;
    volatile LeFrame *frame = &radio->frame;
    le_current_radio = radio;
    le_set_priority(radio, LE_PRIORITY_CONNECTED);
    frame->anchor = ANCHOR_VALID;
    frame->tx_toggle &= ~2;
    frame->rx_toggle = 0;
    frame->access_address[0] = bt_read16(parameters->access, 0);
    frame->access_address[1] = bt_read16(parameters->access, 2);
    frame->crc[0] = bt_read16(parameters->crc, 0);
    frame->crc[1] = parameters->crc[2];
    /* The radio may read the frame between these updates. */
    frame->options |= 4;
    frame->options &= ~(1 << 9);
    frame->options |= 0xc00;
    frame->options |= 0x1000;
    frame->interframe = (frame->interframe & ~0x30) | 0x10;
    frame->tx0_control |= LE_BUFFER_FREE;
    frame->tx1_control |= LE_BUFFER_FREE;
    if (!slot->phy[2])
        slot->radio->frame.anchor |= 4;

    /* Program the anchor before clearing its software validity flag.
     * The radio may have changed state during that operation. */
    if (radio->state == LE_INITIATING)
        le_set_instant(slot, 0);
    radio->instant_valid = 0;
    if (radio->state == LE_INITIATING) {
        le_anchor_write(slot, ANCHOR_OFFSET, 0);
        le_schedule(slot, parameters->window_offset * 2 + 4);
        le_set_mode(slot, LE_CENTRAL, 0, parameters->latency);
    } else {
        le_set_mode(slot, LE_PERIPHERAL, !!parameters->latency, parameters->latency);
        le_set_widening(radio, parameters->widening);
        radio->hold = START_EVENTS;
    }
    le_clear_timeout(slot);
    if (radio->state == LE_CENTRAL)
        le_set_interval(slot, 0);
    le_set_window(radio, WINDOW_LEAD_US, (parameters->window + 1) * INTERVAL_US);
    le_set_period(slot, parameters->interval * INTERVAL_US, 1);
    le_set_channels(radio, parameters->channels);
    unsigned hop = parameters->hop_and_accuracy & LE_HOP_BITS;
    le_set_hop(slot, hop << ANCHOR_HOP_SHIFT | hop);
    if (radio->state != LE_CENTRAL)
        start_peripheral(slot, parameters);
}

static void update_connection(LeSlot *slot, const LeParameters *parameters)
{
    LeRadio *radio = slot->radio;
    unsigned offset;
    if (radio->state == LE_CENTRAL) {
        offset = parameters->window_offset * 2;
        le_set_window(radio, WINDOW_LEAD_US, parameters->window * INTERVAL_US + BT_SLOT_US);
        le_set_mode(slot, LE_CENTRAL, 0, parameters->latency);
    } else {
        offset = parameters->window_offset;
        if (offset)
            offset = offset * 2 - 1;
        le_set_window(radio, WINDOW_LEAD_US,
                      parameters->window * INTERVAL_US + parameters->widening_offset + BT_SLOT_US);
        le_set_mode(slot, LE_PERIPHERAL, !!parameters->latency, parameters->latency);
        le_set_widening(radio, parameters->widening);
    }
    le_set_offset(slot, offset);
    le_set_period(slot, parameters->interval * INTERVAL_US, 1);
}

/* LE_LOAD_ADV_DATA and LE_LOAD_SCAN_RESPONSE have two callers. A live
 * update passes a byte pointer. Scheduling passes an AdvData by value,
 * for which PI32v2 supplies the address of the caller's temporary copy.
 * Read that common word without applying va_arg to mismatched C types. */
_Static_assert(sizeof(va_list) == sizeof(char *) && sizeof(unsigned) == 4, "PI32v2 word slots");
_Static_assert(sizeof(const uint8_t *) == sizeof(unsigned), "PI32v2 record pointer");
static const uint8_t *adv_record(va_list *cursor)
{
    const unsigned *slot = (const unsigned *)*cursor;
    const uint8_t *record;
    *cursor += sizeof record;
    __builtin_memcpy((void *)&record, slot, sizeof record);
    return record;
}

/* A record is a length and that many bytes. */
static uint8_t load_record(uint8_t *target, const uint8_t *record)
{
    uint8_t length = *record++;
    memcpy(target, record, length);
    return length;
}

void le_control(LeSlot *slot, LeControl command, ...)
{
    va_list args;
    va_start(args, command);
    LeRadio *radio = slot->radio;
    switch (command) {
        case LE_SET_IV:
            memcpy(radio->iv, va_arg(args, uint8_t *), sizeof radio->iv);
            break;
        case LE_SET_KEY:
            memcpy(radio->session_key, va_arg(args, uint8_t *), sizeof radio->session_key);
            break;
        case LE_SET_LOCAL: {
            uint8_t kind = va_arg(args, unsigned);
            set_local(radio, kind, va_arg(args, uint8_t *));
            break;
        }
        case LE_SET_PEER: {
            unsigned kind = va_arg(args, unsigned);
            le_peer_address(radio, (uint8_t)kind, va_arg(args, uint8_t *));
            break;
        }
        case LE_SET_INSTANT:
            le_set_instant(slot, va_arg(args, unsigned));
            le_set_priority(radio, LE_PRIORITY_HIGH);
            break;
        case LE_SET_WINDOW: {
            unsigned lead = va_arg(args, unsigned);
            le_set_window(radio, lead, va_arg(args, uint32_t));
            break;
        }
        case LE_ENTER_CONNECTION:
            enter_connection(slot, va_arg(args, LeParameters *));
            break;
        case LE_UPDATE_CONNECTION:
            update_connection(slot, va_arg(args, LeParameters *));
            break;
        case LE_SET_CHANNELS:
            le_set_channels(radio, va_arg(args, uint8_t *));
            break;
        case LE_SET_FILTER_ADDRESS: {
            uint8_t kind = va_arg(args, unsigned);
            set_filter_address(radio, kind, va_arg(args, uint8_t *));
            break;
        }
        case LE_TX_ENCRYPTION:
            radio->tx_enabled = va_arg(args, unsigned);
            if (!radio->tx_enabled) {
                radio->tx_counter = 0;
                radio->tx_counter_high = 0;
            }
            break;
        case LE_RX_ENCRYPTION:
            radio->rx_enabled = va_arg(args, unsigned);
            if (!radio->rx_enabled) {
                radio->rx_counter = 0;
                radio->rx_counter_high = 0;
            }
            break;
        case LE_REPLACE_ADDRESS: {
            uint8_t kind = va_arg(args, unsigned);
            replace_address(radio, kind, va_arg(args, uint8_t *));
            break;
        }
        /* This controller has no LE privacy, and its receive buffers fit
         * the longest packet. */
        case LE_SET_PRIVACY:
        case LE_ACCEPT_REQUEST:
        case LE_SET_RX_LENGTH:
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
        case LE_SET_RF_DEBUG: {
            unsigned argument = va_arg(args, unsigned);
            if (LE_CONTROL)
                LE_PORT->event_trigger = LE_DEBUG_SIGNAL((uint16_t)argument);
            break;
        }
        case LE_LOAD_ADV_DATA:
            radio->adv_length = load_record(radio->adv_data, adv_record(&args));
            radio->flush = 1;
            break;
        case LE_LOAD_SCAN_RESPONSE:
            radio->scan_length = load_record(radio->scan_response, adv_record(&args));
            radio->flush = 1;
            break;
        case LE_SET_HOLD:
            radio->hold = va_arg(args, unsigned);
            break;
    }
    va_end(args);
}

void le_set_interval(LeSlot *slot, unsigned interval)
{
    LeRadio *radio = slot->radio;
    le_anchor_write(slot, ANCHOR_EVENT, interval);
    radio->frame.event_count = 0;
}

void le_set_period(LeSlot *slot, int duration, unsigned enable)
{
    /* The anchor port takes a signed slot count, split after division. */
    int period = duration / BT_SLOT_US;
    le_anchor_write(slot, ANCHOR_PERIOD_LOW, (uint16_t)period);
    le_anchor_write(slot, ANCHOR_PERIOD_HIGH, enable * ANCHOR_VALID | (period >> 16));
}

void le_set_hop(LeSlot *slot, unsigned hop)
{
    le_anchor_write(slot, ANCHOR_HOP, hop | ANCHOR_VALID);
}

/* Connection timing is specified in 1.25 ms units, twice a radio slot. */
#define WINDOW_START(p) ((p)->window_offset * 2)
#define NEXT_WINDOW(p)  (WINDOW_START(p) + (p)->interval * 2)

/* Near the end of the advertising clock, pick the first window after
 * rollover. The terminal slot itself wraps the unsigned remaining count.
 * The port reads the connection parameters for each half of the clock. */
void le_schedule_wrap(unsigned clock, unsigned bits, LeSlot *slot, const LeParameters *parameters)
{
    /* From this bit on the slot is too short to program the clock. */
    enum { LAST_BIT = 424 };
    while (bits >= LAST_BIT) {
        clock = le_clock(slot);
        bits = (uint16_t)LE_PORT->bit_count;
    }
    le_anchor_write(slot, ANCHOR_OFFSET,
                    le_anchor_read(slot, ANCHOR_OFFSET) & (uint16_t)~ANCHOR_VALID);
    unsigned remaining = LAST_ADV_SLOT - 1 - clock;
    if (WINDOW_START(parameters) <= remaining) {
        le_anchor_write(slot, ANCHOR_CLOCK_LOW, NEXT_WINDOW(parameters) - remaining - 1);
        le_anchor_write(slot, ANCHOR_CLOCK_HIGH,
                        ((NEXT_WINDOW(parameters) - remaining - 1) >> 16) | ANCHOR_VALID);
        le_set_interval(slot, 1);
        unsigned hop = parameters->hop_and_accuracy & LE_HOP_BITS;
        le_set_hop(slot, hop << ANCHOR_HOP_SHIFT | hop << 1);
    } else {
        le_anchor_write(slot, ANCHOR_CLOCK_LOW, WINDOW_START(parameters) - remaining - 1);
        le_anchor_write(slot, ANCHOR_CLOCK_HIGH,
                        ((WINDOW_START(parameters) - remaining - 1) >> 16) | ANCHOR_VALID);
    }
}
