#ifndef SI_BLUETOOTH_BASEBAND_H
#define SI_BLUETOOTH_BASEBAND_H

#include "bluetooth/bulk.h"

/* Prefix of a control frame in BR/EDR exchange memory. The baseband owns
 * its buffer flags and consumes two alternating TX descriptors. */
typedef struct {
    uint8_t address[6], parity[5], channel;
    uint8_t mode, format, rx_toggle, tx_toggle;
    uint16_t window, rx_limit;
    uint8_t tx_power, tx_frequency, rssi, rx_frequency;
    volatile uint16_t tx_pointer[2], rx_pointer[2];
    volatile uint16_t link_control[2], tx_header[2];
    uint16_t rx_status[2], rx_header[2];
    uint32_t clock_offset, rx_clock;
    uint16_t bit_offset, rx_bit;
    uint8_t key[16];
    uint16_t esco_rx_status[2], lmp_rx_pointer[2];
    uint16_t acl_priority, esco_priority, buffer_control;
    volatile uint8_t tx_control[2], rx_control[2], rx_buffer_status[2];
} RadioFrame;

_Static_assert(offsetof(RadioFrame, tx_pointer) == 24 && offsetof(RadioFrame, link_control) == 32 &&
                   offsetof(RadioFrame, tx_header) == 36 && offsetof(RadioFrame, tx_control) == 90,
               "BR/EDR control frame");

typedef struct {
    ListHead entry;
    uint8_t index, afh_timer, state, esco_address;
    uint8_t before_mode[31], mode_flags;
    uint8_t link_timing[140]; /* Radio timing and power state still under study. */
    uint8_t power, max_slots, page_scan;
    uint8_t address[6];
    uint32_t device_class;
    uint8_t schedule[28];
    RadioFrame *frame;
    ListHead received, control, user;
    struct EscoLink *esco;
    ReceivePacket *rx;
    TransmitPacket *tx[2];
    struct RoleSwitch *role_switch;
    struct TestMode *test;
} RadioLink;

_Static_assert(offsetof(RadioLink, mode_flags) == 43 && offsetof(RadioLink, address) == 187 &&
                   offsetof(RadioLink, frame) == 228 && offsetof(RadioLink, control) == 240 &&
                   offsetof(RadioLink, user) == 248 && offsetof(RadioLink, tx) == 264 &&
                   offsetof(RadioLink, test) == 276,
               "BR/EDR transmit queues");

extern ListHead radio_links;
extern struct PageScan *page_scan;
extern struct InquiryScan *inquiry_scan;

int classic_all_sniff(void);
void radio_link_control(RadioFrame *frame, unsigned slot, unsigned type);
void radio_tx_prepare(RadioFrame *frame, unsigned slot, const void *payload, unsigned length,
                      unsigned llid, unsigned type);
void radio_tx_clear(RadioFrame *frame, unsigned slot);
void radio_enqueue(RadioLink *link, TransmitPacket *packet);

#endif
