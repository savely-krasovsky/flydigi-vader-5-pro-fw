#ifndef SI_DISCOVERY_H
#define SI_DISCOVERY_H

#include "bluetooth/baseband.h"

typedef struct {
    uint8_t address[6];
    uint8_t parity[5];
    uint32_t clock, clock_offset, device_class;
} RadioPeer;

/* The same decoded synchronization fields travel with a page request,
 * a page scan and an inquiry result. Only an inquiry supplies RSSI. */
typedef struct {
    uint8_t repetition, extended, lt_address;
    int8_t rssi;
    RadioPeer peer;
} FhsInfo;

_Static_assert(sizeof(FhsInfo) == 28 && offsetof(FhsInfo, rssi) == 3 &&
                   offsetof(FhsInfo, peer.address) == 4 && offsetof(FhsInfo, peer.clock) == 16 &&
                   offsetof(FhsInfo, peer.clock_offset) == 20 &&
                   offsetof(FhsInfo, peer.device_class) == 24,
               "Frequency hop synchronization result");

typedef void (*PageCallback)(const uint8_t *address, int reason);

struct Page {
    uint8_t agc, lt_address, backup_address, state, substate, train, train_limit, random;
    uint8_t address[6], parity[5], fhs[20];
    uint16_t clock_offset;
    uint32_t timeout, train_clock;
    RadioActivity activity;
    FhsInfo remote;
    RadioFrame *frame;
    PageCallback complete;
};

struct PageScan {
    uint8_t state, substate, lt_address, backup_address, train, agc, random;
    uint8_t count, index, address[2][6], parity[2][5], fhs[20];
    uint16_t rx_bit, scan_window, clock_offset;
    int16_t bit_offset;
    uint32_t last_clock;
    RadioActivity activity;
    FhsInfo remote;
    RadioFrame *frame;
};

struct InquiryScan {
    uint8_t state, substate, agc, train;
    uint8_t fhs[20], eir[240];
    uint32_t rx_clock, clock_offset;
    RadioActivity activity;
    RadioFrame *frame;
};

_Static_assert(sizeof(struct Page) == 116 && offsetof(struct Page, train) == 5 &&
                   offsetof(struct Page, fhs) == 19 && offsetof(struct Page, timeout) == 44 &&
                   offsetof(struct Page, train_clock) == 48 &&
                   offsetof(struct Page, activity) == 52 &&
                   offsetof(struct Page, remote.peer) == 84 &&
                   offsetof(struct Page, frame) == 108 && offsetof(struct Page, complete) == 112,
               "Outgoing page");
_Static_assert(sizeof(struct PageScan) == 124 && offsetof(struct PageScan, address) == 9 &&
                   offsetof(struct PageScan, parity) == 21 &&
                   offsetof(struct PageScan, fhs) == 31 &&
                   offsetof(struct PageScan, activity) == 64 &&
                   offsetof(struct PageScan, rx_bit) == 52 &&
                   offsetof(struct PageScan, bit_offset) == 58 &&
                   offsetof(struct PageScan, remote.peer.clock_offset) == 112 &&
                   offsetof(struct PageScan, frame) == 120,
               "Page scan");
_Static_assert(sizeof(struct InquiryScan) == 304 && offsetof(struct InquiryScan, fhs) == 4 &&
                   offsetof(struct InquiryScan, eir) == 24 &&
                   offsetof(struct InquiryScan, rx_clock) == 264 &&
                   offsetof(struct InquiryScan, activity) == 272 &&
                   offsetof(struct InquiryScan, frame) == 300,
               "Inquiry scan");

enum { PAGE_ABORTED = -22, PAGE_EXPIRED = -35 };

typedef struct {
    uint8_t address[6], name_request, repetition;
    uint32_t clock_offset, timer;
} PageRequest;

_Static_assert(sizeof(PageRequest) == 16 && offsetof(PageRequest, name_request) == 6 &&
                   offsetof(PageRequest, repetition) == 7 &&
                   offsetof(PageRequest, clock_offset) == 8 && offsetof(PageRequest, timer) == 12,
               "Page request");

extern const uint8_t general_inquiry_address[6];
extern const uint8_t general_inquiry_parity[5];
uint16_t discovery_sync_bit(RadioFrame *frame);
FhsInfo *discovery_read_fhs(FhsInfo *remote, const uint8_t *packet);
void discovery_accept_page(void);
void radio_scan_gain(RadioFrame *frame, uint8_t *index);
unsigned listen_for_page(RadioActivity *activity);
bool discovery_receive(RadioFrame *frame);
void discovery_enable_link(RadioFrame *frame, bool initiator);
void discovery_update_train(RadioFrame *frame, uint8_t *train, uint32_t *last, uint32_t now,
                            unsigned period);
void discovery_timeout(void);
void radio_open_link(RadioFrame *frame, const FhsInfo *remote, unsigned role, int16_t bit_offset);
void discovery_alarm(unsigned delay);
void discovery_cancel_alarm(void);
extern PageRequest page_request;
void radio_release_address(uint8_t address);
void radio_stop_page(bool release_address);
void radio_cancel_page(void);
/* Link manager requests and internal radio transitions have separate
 * entry points. Both paths release the same scan resources. */
void radio_cancel_page_scan(void);
void radio_cancel_inquiry_scan(void);
void radio_stop_page_scan(void);
void radio_stop_inquiry_scan(void);
void radio_start_page(uint8_t repetition, uint32_t offset);
void radio_start_page_scan(void);
void radio_start_inquiry_scan(unsigned mode);

#endif
