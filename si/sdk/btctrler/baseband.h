#ifndef SI_BLUETOOTH_BASEBAND_H
#define SI_BLUETOOTH_BASEBAND_H

#include "sdk/btctrler/activity.h"
#include "sdk/btctrler/bulk.h"
#include "sdk/btctrler/frame.h"
#include "kernel/semaphore.h"
#include <stdbool.h>

/* RadioPowerControl.flags. The interval is an index into the retry intervals. */
enum {
    LINK_POWER_MINIMUM = 1 << 0,
    LINK_POWER_MAXIMUM = 1 << 1,
    LINK_POWER_PENDING = 1 << 2,
    LINK_POWER_INTERVAL_SHIFT = 3,
    LINK_POWER_INTERVAL = 15 << LINK_POWER_INTERVAL_SHIFT,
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

/* RadioLink.link_flags */
enum {
    LINK_TX_BUSY = 1 << 0,
    LINK_TWS = 1 << 2,
    LINK_ROLE_SHIFT = 3,
    LINK_SLAVE = 1 << LINK_ROLE_SHIFT,
};

/* RadioLink.mode_flags */
enum {
    MODE_AWAKE = 1 << 0,
    MODE_SLEEPING = 1 << 1,
    MODE_UNSNIFF_SENT = 1 << 2,
    MODE_EXTEND_WINDOW = 1 << 3,
};

/* The role argument of the functions that open a link. */
enum LinkRole { LINK_ROLE_MASTER = 0, LINK_ROLE_SLAVE = 1 };

/* Baseband.state */
enum {
    BASEBAND_PAGING = 1 << 0,
    BASEBAND_PAGE_SCAN = 1 << 2,
    BASEBAND_INQUIRY_SCAN = 1 << 3,
    BASEBAND_CONNECTED = 1 << 4,
    BASEBAND_ROLE_SWITCH = 1 << 5,
    BASEBAND_SEARCH = 1 << 7,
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

/* The controller uses LT_ADDR 1 to 7. Baseband.addresses has a bit for each. */
enum { LAST_LT_ADDRESS = 7 };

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

/* Links that own a frame. */
static inline int radio_active_links(void)
{
    int active = 0;
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        const RadioLink *link = (const RadioLink *)entry;
        if (link->frame)
            ++active;
    }
    return active;
}

void radio_link_control(RadioFrame *frame, unsigned slot, unsigned type);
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
