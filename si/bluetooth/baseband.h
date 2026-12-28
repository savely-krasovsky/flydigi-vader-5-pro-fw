#ifndef SI_BLUETOOTH_BASEBAND_H
#define SI_BLUETOOTH_BASEBAND_H

#include "bluetooth/activity.h"
#include "bluetooth/bulk.h"
#include "kernel/semaphore.h"
#include <stdbool.h>

typedef struct {
    volatile uint32_t tx_power, rx_gain, tx_settings, rx_settings, pll, modem;
    volatile uint16_t rssi[4];
    volatile uint32_t analog;
} RadioSettings;

/* The baseband reads and writes these descriptors concurrently with the
 * controller. Keep each register access at its native bus width. */
typedef struct {
    volatile uint16_t address[3], parity[2];
    volatile uint8_t parity_high, channel;
    volatile uint8_t mode, format;
    volatile uint8_t rx_toggle, tx_toggle;
    volatile uint16_t window;
    volatile uint16_t rx_limit;
    volatile uint8_t tx_power, tx_frequency, rssi, rx_frequency;
    volatile uint16_t tx_pointer[2], rx_pointer[2];
    /* Setup addresses the low and high halfwords separately. Once
     * active, the frame toggle indexes the same two DMA banks. */
    union {
        struct {
            volatile uint16_t link_control_low, link_control_high;
        };
        volatile uint16_t link_control[2];
    };
    union {
        struct {
            volatile uint16_t tx_header_low, tx_header_high;
        };
        volatile uint16_t tx_header[2];
    };
    union {
        struct {
            volatile uint16_t rx_status_low, rx_status_high;
        };
        volatile uint16_t rx_status[2];
    };
    union {
        struct {
            volatile uint16_t rx_header_low, rx_header_high;
        };
        volatile uint16_t rx_header[2];
    };
    volatile uint16_t clock_offset_low, clock_offset_high;
    volatile uint16_t rx_clock_low, rx_clock_high;
    volatile uint16_t bit_offset;
    volatile uint16_t rx_bit;
    volatile uint16_t key[8];
    volatile uint16_t esco_rx_status[2], lmp_rx_pointer[2];
    volatile uint16_t acl_priority, esco_priority;
    volatile uint16_t buffer_control;
    volatile uint8_t tx_control[2], rx_control[2], rx_buffer_status[2];
    volatile uint16_t tws_control, tws_word[4];
    volatile uint8_t tws_status[2];
    RadioSettings primary, secondary;
} RadioFrame;

_Static_assert(sizeof(RadioFrame) == 180 && offsetof(RadioFrame, primary) == 108 &&
                   offsetof(RadioFrame, secondary) == 144 &&
                   offsetof(RadioFrame, tx_pointer) == 24 && offsetof(RadioFrame, key) == 60 &&
                   offsetof(RadioFrame, link_control) == 32 &&
                   offsetof(RadioFrame, tx_header) == 36 &&
                   offsetof(RadioFrame, rx_clock_low) == 52 &&
                   offsetof(RadioFrame, rx_clock_high) == 54 &&
                   offsetof(RadioFrame, tx_control) == 90,
               "BR/EDR control frame");
_Static_assert(offsetof(RadioFrame, link_control_high) == 34 &&
                   offsetof(RadioFrame, tx_header_high) == 38 &&
                   offsetof(RadioFrame, rx_status_high) == 42 &&
                   offsetof(RadioFrame, rx_header_high) == 46,
               "BR/EDR control frame high bank");
_Static_assert(offsetof(RadioFrame, rx_toggle) == 14 && offsetof(RadioFrame, tx_toggle) == 15 &&
                   offsetof(RadioFrame, rx_status) == 40 && offsetof(RadioFrame, rx_header) == 44 &&
                   offsetof(RadioFrame, clock_offset_low) == 48 &&
                   offsetof(RadioFrame, clock_offset_high) == 50 &&
                   offsetof(RadioFrame, rx_bit) == 58 && offsetof(RadioFrame, rx_control) == 92 &&
                   offsetof(RadioFrame, primary.rssi[2]) == 136 &&
                   offsetof(RadioFrame, primary.rssi[3]) == 138,
               "BR/EDR receive descriptor");

enum {
    LINK_POWER_MINIMUM = 1,
    LINK_POWER_MAXIMUM = 2,
    LINK_POWER_PENDING = 4,
    LINK_POWER_INTERVAL = 0x78,
};

enum LinkPowerAdjustment {
    POWER_UNCHANGED,
    POWER_DECREASE,
    POWER_INCREASE,
};

typedef struct {
    /* RX publishes a request before advancing the retry interval.
     * TX completion and the peer's LMP responses also change these flags. */
    volatile uint8_t flags;
    uint8_t decreases, increases;
    uint16_t samples;
} RadioPowerControl;

_Static_assert(sizeof(RadioPowerControl) == 6 && offsetof(RadioPowerControl, flags) == 0 &&
                   offsetof(RadioPowerControl, decreases) == 1 &&
                   offsetof(RadioPowerControl, increases) == 2 &&
                   offsetof(RadioPowerControl, samples) == 4,
               "Classic power control");

typedef struct {
    ListHead entry;
    uint8_t index, afh_timer, state, esco_address;
    uint8_t wide_window, sync_train, broadcast_train, rx_blocked, rx_state, discard_acl;
    uint8_t test_connection, acl_enabled, sequence_error, previous_clock;
    uint8_t current_clock, window_count, stable_count, rx_pending, packet_offset, frequency_samples;
    uint8_t schedule_delay, channel_map[10], link_flags;
    uint8_t before_mode[3];
    /* The RX interrupt clears the extension request while the scheduler
     * selects the sniff clock. TX also updates the unsniff indication. */
    volatile uint8_t mode_flags;
    RadioPowerControl power_control;
    int16_t last_bit_offset;
    uint16_t slot_phase;
    int16_t slot_correction;
    uint8_t before_supervision[2];
    /* RX and TWS refresh the clock sampled by the supervision IRQ.
     * A zero timeout disarms it while the first timestamp is published. */
    volatile uint16_t supervision_timeout;
    volatile uint32_t supervision_start;
    uint16_t extra_window, window_samples[10];
    uint8_t before_error[2];
    int16_t frequency_error;
    uint8_t before_rx_buffer[2];
    uint8_t *rx_buffer[2];
    uint32_t link_clock;
    Semaphore voice_ready;
    int8_t power;
    uint8_t max_slots, page_scan;
    uint8_t address[6];
    uint32_t device_class;
    RadioActivity activity;
    RadioFrame *frame;
    ListHead received, control, user;
    struct EscoLink *esco;
    ReceivePacket *rx;
    TransmitPacket *tx[2];
    struct RadioRoleSwitch *role_switch;
    struct TestMode *test;
} RadioLink;

_Static_assert(
    sizeof(RadioLink) == 280 && offsetof(RadioLink, supervision_timeout) == 58 &&
        offsetof(RadioLink, supervision_start) == 60 && offsetof(RadioLink, extra_window) == 64 &&
        offsetof(RadioLink, rx_blocked) == 15 && offsetof(RadioLink, frequency_samples) == 27 &&
        offsetof(RadioLink, power_control) == 44 &&
        offsetof(RadioLink, power_control.samples) == 48 &&
        offsetof(RadioLink, frequency_error) == 88 && offsetof(RadioLink, last_bit_offset) == 50 &&
        offsetof(RadioLink, slot_phase) == 52 && offsetof(RadioLink, slot_correction) == 54 &&
        offsetof(RadioLink, discard_acl) == 17 && offsetof(RadioLink, rx_buffer) == 92 &&
        offsetof(RadioLink, power) == 184 && offsetof(RadioLink, link_flags) == 39 &&
        offsetof(RadioLink, mode_flags) == 43 && offsetof(RadioLink, address) == 187 &&
        offsetof(RadioLink, activity) == 200 && offsetof(RadioLink, frame) == 228 &&
        offsetof(RadioLink, control) == 240 && offsetof(RadioLink, user) == 248 &&
        offsetof(RadioLink, tx) == 264 && offsetof(RadioLink, test) == 276,
    "BR/EDR transmit queues");

enum { LINK_TWS = 1 << 2, LINK_ROLE_SHIFT = 3, LINK_SLAVE = 1 << LINK_ROLE_SHIFT };
enum { MODE_UNSNIFF_SENT = 1 << 2 };

enum {
    BASEBAND_PAGING = 1,
    BASEBAND_PAGE_SCAN = 4,
    BASEBAND_INQUIRY_SCAN = 8,
    BASEBAND_ROLE_SWITCH = 32
};

enum { CLASSIC_TIMERS = 8 };

typedef void (*SlotCallback)(void *context);

typedef struct {
    void *context;
    SlotCallback handler; /* Bit zero releases the timer after the callback. */
} SlotTimer;

_Static_assert(sizeof(SlotTimer) == 8 && offsetof(SlotTimer, handler) == 4,
               "Classic slot callback and context");

typedef struct {
    ListHead *client;
    uint32_t deadline, clock;
    uint8_t state;
} ClassicPower;

typedef struct {
    ListHead links;
    struct SniffWindow *window;
    RadioLink *test_link;
    SlotTimer timers[CLASSIC_TIMERS];
    ClassicPower power;
    uint8_t timers_used, last_sequence, addresses, state;
    uint16_t supervision_timer;
    uint8_t peer_state, esco_used;
} Baseband;

_Static_assert(sizeof(Baseband) == 104 && offsetof(Baseband, timers) == 16 &&
                   offsetof(Baseband, power) == 80 && offsetof(Baseband, timers_used) == 96,
               "Classic radio state");

extern Baseband baseband;
extern struct PageScan *page_scan;
extern struct InquiryScan *inquiry_scan;
extern struct Page *page;
extern struct Inquiry *inquiry;
extern struct RandomPage *random_page;

int classic_all_sniff(void);
unsigned radio_set_power(RadioLink *link, bool relative, int8_t level);
unsigned radio_allocate_address(void);
void radio_link_control(RadioFrame *frame, unsigned slot, unsigned type);
void radio_tx_prepare(RadioFrame *frame, unsigned slot, const void *payload, unsigned length,
                      unsigned llid, unsigned type);
void radio_tx_clear(RadioFrame *frame, unsigned slot);
static inline bool radio_queue_empty(const ListHead *head)
{
    return head->next == head;
}

RadioLink *radio_allocate_link(void);
void radio_queue_add(ListHead *entry, ListHead *head);
void radio_queue_join(ListHead *next, ListHead *previous);
void radio_queue_detach(ListHead *entry);
void radio_enqueue(RadioLink *link, TransmitPacket *packet);

#endif
