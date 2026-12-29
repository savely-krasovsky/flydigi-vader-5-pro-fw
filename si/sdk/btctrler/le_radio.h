#ifndef SI_LE_RADIO_H
#define SI_LE_RADIO_H

#include "base/list.h"
#include "sdk/btctrler/packet_pool.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { LE_INSTANCES = 8, LE_SLOTS = 2, LE_MAX_PAYLOAD = 251 };
enum { LE_DATA_CHANNELS = 37, LE_CHANNELS = 40 };
enum { LE_MIC_SIZE = 4, LE_RX_CAPACITY = LE_MAX_PAYLOAD + LE_MIC_SIZE };
/* The nonce of the cipher is a packet counter of 39 bits, a bit for the direction
 * and the vector of the session. */
enum { LE_NONCE_SIZE = 13, LE_NONCE_FROM_CENTRAL = 0x80 };

/* LeRadio.state, which the radio also gets in the mode word. */
enum {
    LE_STANDBY,
    LE_SCANNING,
    LE_ADVERTISING = 2,
    LE_INITIATING = 3,
    LE_CENTRAL = 6,
    LE_PERIPHERAL = 7,
    LE_CLOSED = 8
};

/* LeRadio.substate of a scanner or initiator, which share the radio. */
enum { LE_SUSPENDED = 1, LE_RESUMED };

/* LeRadio.latency_state: whether the radio may skip events. */
enum { LE_LATENCY_ALLOWED, LE_LATENCY_DISABLED };

/* The words behind the anchor port of a slot. */
enum {
    ANCHOR_CLOCK_LOW,
    ANCHOR_PERIOD_LOW,
    ANCHOR_MODE,
    ANCHOR_EVENT,
    ANCHOR_OFFSET,
    ANCHOR_INSTANT,
    ANCHOR_HOP,
    ANCHOR_BIT_OFFSET,
    ANCHOR_TIMEOUT,
    ANCHOR_LATENCY,
    ANCHOR_CLOCK_HIGH = 14,
    ANCHOR_PERIOD_HIGH,
    ANCHOR_ADVANCE,
    ANCHOR_WORDS
};

enum { ANCHOR_VALID = 1 << 15, ANCHOR_HIGH_BITS = 255 };
enum { ANCHOR_USE_LATENCY = 1 << 11, ANCHOR_LATENCY_COUNT = 511 };
enum { ANCHOR_LATCH_LATENCY = 1 << 6, ANCHOR_LATENCY_SHIFT = 7 };
enum { ANCHOR_HOP_SHIFT = 8, ANCHOR_HOP_BITS = 31 };

/* LE_PORT->status */
enum {
    LE_SLEEP_REQUEST = 1 << 0,
    LE_RADIO_BUSY = 1 << 1,
    LE_CLOCK_RESTORED = 1 << 2,
    LE_CLOCK_STOPPED = 1 << 3,
    LE_SLEEP_ENABLE = 1 << 5,
    LE_WAKE_ACKNOWLEDGE = 1 << 6,
    LE_WAKE_PENDING = 1 << 7,
    LE_CHECK_STATE = 1 << 8
};

/* The interrupt registers have the event of slot n in bit n and its
 * received packet in bit n + 8. */
enum { LE_RX_INTERRUPT = 8 };

/* LE_PORT->event_trigger selects a debug signal. */
#define LE_DEBUG_SIGNAL(index) ((index) << 8 | 1)

/* LeRadio.priority. A held slot keeps the priority that the radio has. */
enum { LE_PRIORITY_LEVEL = 31, LE_PRIORITY_HELD = 1 << 5, LE_PRIORITY_RESERVED = 1 << 6 };
enum {
    LE_PRIORITY_LOW = 19,
    LE_PRIORITY_ADVERTISING = 26,
    LE_PRIORITY_CONNECTED = 28,
    LE_PRIORITY_HIGH = 30
};

/* LeFrame.tx0_control and its three siblings: software owns the bank. */
enum { LE_BUFFER_FREE = 1 };

/* LeFrame.filter */
enum {
    LE_FILTER_ADDRESS = 1 << 0,
    LE_FILTER_SCAN = 1 << 3,
    LE_FILTER_CONNECTION = 1 << 4,
    LE_FILTER_RANDOM = 1 << 8
};

/* LeFrame.adv_index has the bits between two packets of an advertising
 * event and above them the number of packets. */
enum { LE_ADV_COUNT_SHIFT = 14 };

typedef struct {
    uint8_t kind, address[6];
} LeAddress;

/* The slot table uses offsets from the start of LE exchange RAM. The
 * first 324 bytes of each frame are shared directly with the radio. */
typedef struct {
    uint16_t anchor, bit_offset, adv_index, format, options, access_address[2];
    volatile uint16_t tx_toggle, rx_toggle;
    volatile uint16_t tx0_pointer, tx1_pointer, tx0_adv, tx1_adv, tx0_data, tx1_data;
    volatile uint16_t rx0_pointer, rx1_pointer;
    volatile uint16_t window[2];
    /* A completed bank owns a stable pair of headers and a status
     * halfword. The live channel and event counter can still advance. */
    uint16_t rx0_adv, rx1_adv, rx0_data, rx1_data;
    volatile uint16_t channel_map[3];
    volatile uint16_t last_channel;
    uint16_t rx_limit;
    uint16_t rx0_status, rx1_status;
    volatile uint16_t filter;
    volatile uint16_t whitelist[3];
    uint16_t crc[2], widen[2];
    volatile uint16_t target[3], local[3];
    volatile uint16_t event_count;
    uint16_t rx_bit, frame_spacing, priority_status, priority;
    volatile uint16_t interframe;
    volatile uint8_t tx0_control, tx1_control, rx0_control, rx1_control;
    volatile uint8_t frequency_index[2][LE_CHANNELS], frequencies[2][LE_CHANNELS];
    uint16_t extended_phy[2], extended_spacing[2], extended_packet, extended_window;
    uint16_t extended_control[2], advertising_id, reserved[3];
    uint32_t tx_power, rx_gain, tx_settings, rx_settings, pll, modem;
    uint16_t rssi[4];
    uint32_t analog;
} LeFrame;

typedef struct {
    ListHead entry;
    void (*sent)(void *context);
    union {
        uint16_t header;
        struct {
            uint8_t type : 4, llid : 2, tx_random : 1, rx_random : 1;
            uint8_t sequence : 1, more_data : 1;
        };
    };
    uint8_t length, channel_select;
    uint8_t payload[];
} LePacket;

/* The LLID of a packet. */
enum { LE_ACL_CONTINUATION = 1, LE_ACL_FIRST, LE_CONTROL_LLID };
enum { LE_TYPE = 15, LE_LLID_SHIFT = 4, LE_ADDRESSES = 0xc0, LE_MORE_DATA = 1 << 9 };

struct LeReceive {
    ListHead entry;
    /* The RX and TX descriptors store the address flags in opposite orders. */
    union {
        uint16_t header;
        struct {
            uint8_t type : 4, llid : 2, rx_random : 1, tx_random : 1;
            uint8_t next_sequence : 1, sequence : 1, more_data : 1;
        };
    };
    uint8_t length, channel;
    uint16_t event_count;
    uint8_t dma_header[7], acl_header[4], payload[];
};

/* An empty continuation only acknowledges the previous packet. */
static inline bool le_has_content(const struct LeReceive *packet)
{
    return ((packet->header >> LE_LLID_SHIFT) & 3) != LE_ACL_CONTINUATION || packet->length;
}

typedef struct {
    void (*received)(void *context, struct LeReceive *packet);
    void (*transmitted)(void *context, const LePacket *packet);
    void (*event)(void *context, unsigned event);
} LeCallbacks;

typedef struct {
    LeFrame frame;
    uint8_t acknowledged, initialized, rx_valid, rx_flags;
    uint32_t widen, window;
    uint8_t tx_sequence, channel, state, substate, gain, power, latency, latency_state;
    uint16_t latency_count, hold;
    uint8_t reserved, instant_valid;
    uint16_t instant;
    uint32_t clock, interval;
    LeAddress local, peer;
    struct LeReceive *rx[2];
    LePacket *tx[2];
    ListHead received, control, data;
    uint8_t rx_enabled, tx_enabled, tx_counter_high, rx_counter_high;
    uint32_t tx_counter, rx_counter;
    uint8_t iv[8], session_key[16];
    uint8_t backoff[10], scan_gain, configured_power, configured_gain;
    uint16_t gain_buffer[2];
    void *context;
    const LeCallbacks *callbacks;
    uint32_t connection_started;
    uint32_t *registers;
    uint8_t privacy, stop_after_tx;
    uint16_t tx_limit;
    volatile unsigned tx_lock;
    uint32_t tx_pending;
    uint8_t block_data, block_control;
    uint8_t consecutive, before_rx_history;
    uint16_t rx_history[10], rx_adjust;
    uint8_t adv_length, adv_data[31], scan_length, scan_response[31];
    uint8_t flush, priority;
    uint8_t in_use;
} LeRadio;

typedef struct {
    LeRadio *radio;
    struct LeExtended *extended;
    struct LeScan *scan;
    uint8_t phy[4], sequence, options[3];
    ListHead *power_control;
    uint8_t override_sequence;
} LeSlot;

typedef struct {
    volatile uint16_t instances[LE_INSTANCES];
    LeSlot slots[LE_SLOTS];
    LeRadio radios[LE_SLOTS];
    /* The radio reserves eight RX and sixteen TX packet budgets.
     * Word rounding leaves room for seven and fifteen full frames. */
    uint8_t receive_pool[PACKET_POOL_BYTES(8, sizeof(struct LeReceive) + LE_RX_CAPACITY)];
    uint8_t transmit_pool[PACKET_POOL_BYTES(16, sizeof(LePacket) + LE_MAX_PAYLOAD + LE_MIC_SIZE)];
} LeExchange;

typedef struct {
    LeExchange exchange;
    uint8_t active_slots;
} LeController;

_Static_assert(offsetof(LeController, active_slots) == 0x2140 && sizeof(LeController) == 0x2144,
               "LE software state follows exchange RAM");

_Static_assert(offsetof(LeFrame, anchor) == 0 && offsetof(LeFrame, options) == 8,
               "LE connection frame");
_Static_assert(offsetof(LeFrame, tx0_pointer) == 18 && offsetof(LeFrame, tx1_pointer) == 20 &&
                   offsetof(LeFrame, tx0_adv) == 22 && offsetof(LeFrame, tx1_adv) == 24 &&
                   offsetof(LeFrame, tx0_data) == 26 && offsetof(LeFrame, tx1_data) == 28,
               "LE transmit banks");
_Static_assert(offsetof(LeFrame, rx0_pointer) == 30 && offsetof(LeFrame, rx1_pointer) == 32 &&
                   offsetof(LeFrame, window) == 34 && offsetof(LeFrame, rx0_control) == 102 &&
                   offsetof(LeFrame, rx1_control) == 103,
               "LE receive banks");
_Static_assert(sizeof(LeFrame) == 324 && offsetof(LeFrame, rx0_adv) == 38 &&
                   offsetof(LeFrame, rx1_adv) == 40 && offsetof(LeFrame, rx0_data) == 42 &&
                   offsetof(LeFrame, rx1_data) == 44 && offsetof(LeFrame, rx0_status) == 56 &&
                   offsetof(LeFrame, rx1_status) == 58 && offsetof(LeFrame, event_count) == 88 &&
                   offsetof(LeFrame, tx0_control) == 100 && offsetof(LeFrame, tx1_control) == 101,
               "LE control frame");
_Static_assert(offsetof(LeFrame, channel_map) == 46 && offsetof(LeFrame, filter) == 60 &&
                   offsetof(LeFrame, target) == 76 && offsetof(LeFrame, local) == 82 &&
                   offsetof(LeFrame, frequency_index) == 104 &&
                   offsetof(LeFrame, frequencies) == 184,
               "LE channel and address tables");
_Static_assert(offsetof(LeFrame, frame_spacing) == 92 && offsetof(LeFrame, interframe) == 98 &&
                   offsetof(LeFrame, tx_power) == 288 && offsetof(LeFrame, tx_settings) == 296 &&
                   offsetof(LeFrame, pll) == 304 && offsetof(LeFrame, rssi) == 312,
               "LE frame setup registers");
_Static_assert(sizeof(LeSlot) == 28 && offsetof(LeSlot, override_sequence) == 24 &&
                   offsetof(LeExchange, slots) == 16 && offsetof(LeExchange, radios) == 72,
               "LE exchange slots");
_Static_assert(sizeof(LePacket) == 16 && offsetof(LePacket, sent) == 8 &&
                   offsetof(LePacket, header) == 12 && offsetof(LePacket, length) == 14 &&
                   offsetof(LePacket, payload) == 16,
               "LE TX packet");
_Static_assert(sizeof(struct LeReceive) == 28 && offsetof(struct LeReceive, header) == 8 &&
                   offsetof(struct LeReceive, length) == 10 &&
                   offsetof(struct LeReceive, event_count) == 12 &&
                   offsetof(struct LeReceive, acl_header) == 21 &&
                   offsetof(struct LeReceive, payload) == 25,
               "LE in-place ACL framing");
_Static_assert(sizeof(LeRadio) == 596 && offsetof(LeRadio, state) == 338 &&
                   offsetof(LeRadio, hold) == 346 && offsetof(LeRadio, instant_valid) == 349 &&
                   offsetof(LeRadio, tx) == 384 && offsetof(LeRadio, control) == 400 &&
                   offsetof(LeRadio, data) == 408 && offsetof(LeRadio, context) == 472 &&
                   offsetof(LeRadio, tx_limit) == 490 && offsetof(LeRadio, consecutive) == 502 &&
                   offsetof(LeRadio, priority) == 591 && offsetof(LeRadio, in_use) == 592,
               "LE radio state");

_Static_assert(offsetof(LeExchange, receive_pool) == 0x4f0 &&
                   offsetof(LeExchange, transmit_pool) == 0xeac && sizeof(LeExchange) == 0x2140,
               "LE DMA memory");

static inline void le_advertising_access(volatile LeFrame *frame)
{
    enum { ADVERTISING_ACCESS = 0x8e89bed6, ADVERTISING_CRC = 0x555555 };
    frame->access_address[0] = (uint16_t)ADVERTISING_ACCESS;
    frame->access_address[1] = ADVERTISING_ACCESS >> 16;
    frame->crc[0] = (uint16_t)ADVERTISING_CRC;
    frame->crc[1] = ADVERTISING_CRC >> 16;
}

extern LeController le_controller;
unsigned le_offset(const void *memory);
void le_anchor_write(LeSlot *slot, uint8_t index, unsigned value);
unsigned le_anchor_read(LeSlot *slot, uint8_t index);
unsigned le_clock(LeSlot *slot);
void le_anchor_stop(LeSlot *slot);
void le_enable_interrupts(LeSlot *slot);
void le_schedule(LeSlot *slot, unsigned start);
void le_enable(LeSlot *slot, unsigned start);
void le_disable(LeSlot *slot);
void le_suspend(LeSlot *slot);
void le_resume(LeSlot *slot);
void le_latency_disable(LeSlot *slot);
void le_set_priority(LeRadio *radio, uint8_t priority);
void le_hold(LeRadio *radio, unsigned count);
bool le_event_pending(void);
void le_prepare_tx(LeSlot *slot, const LePacket *packet, unsigned index);
void le_set_callbacks(LeRadio *radio, void *context, const LeCallbacks *callbacks);
void le_arbitrate(void);
LeSlot *le_slot(unsigned index);

#endif
