#ifndef SI_LE_LINK_H
#define SI_LE_LINK_H

#include "bluetooth/le_radio.h"
#include "bluetooth/worker.h"
#include "bluetooth/packet_pool.h"

typedef struct {
    uint8_t access[4], crc[3], window;
    uint16_t window_offset, interval, latency, timeout;
    uint8_t channels[5], hop_and_accuracy;
    uint16_t widening, widening_offset;
} LeParameters;

typedef struct {
    uint16_t local_tx, local_rx, peer_tx, peer_rx, tx, rx;
    uint16_t local_tx_time, local_rx_time, peer_tx_time, peer_rx_time, tx_time, rx_time;
    uint16_t previous_tx;
} LeDataLength;

typedef struct {
    const uint16_t *actions;
    uint8_t step;
} LeProcedure;

enum { LE_PROCEDURE_SLOTS = 5 };

typedef struct LeLink {
    LeSlot *slot;
    LeAddress local, peer;
    LeParameters parameters;
    ListHead entry;
    uint8_t state, role, accuracy;
    volatile uint16_t event_count;
    uint8_t last_opcode, encrypted, disconnect, blocking;
    LeProcedure procedures[LE_PROCEDURE_SLOTS];
    uint8_t read, write;
    uint32_t pending;
    uint16_t handle, instant;
    volatile unsigned sent_data, sent_control;
    ListHead outstanding;
    uint8_t key[16], master_diversifier[8], slave_diversifier[8], master_iv[4], slave_iv[4];
    uint8_t control_packet[48];
    ListHead on_receive, on_event, after_event;
    unsigned response_timer, supervision_timer;
    uint16_t interval_min, interval_max, latency, timeout;
    uint8_t periodicity;
    uint16_t reference_event, offsets[6];
    LeDataLength length;
    uint8_t phy;
    int8_t rssi;
} LeLink;

typedef struct {
    void *event_memory;
    PacketPool *events;
    Worker worker;
    uint16_t handles;
    uint8_t count;
    ListHead links;
} LeLayer;

typedef struct {
    ListHead entry;
    uint8_t fragments;
} LeTransfer;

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

_Static_assert(sizeof(LeLayer) == 44 && offsetof(LeLayer, links) == 36, "LE link registry");
_Static_assert(sizeof(LeTransfer) == 12 && offsetof(LeTransfer, fragments) == 8, "ACL accounting");
_Static_assert(sizeof(struct LeReceive) == 28 && offsetof(struct LeReceive, header) == 8 &&
                   offsetof(struct LeReceive, length) == 10 &&
                   offsetof(struct LeReceive, event_count) == 12 &&
                   offsetof(struct LeReceive, acl_header) == 21 &&
                   offsetof(struct LeReceive, payload) == 25,
               "LE in-place ACL framing");
_Static_assert(sizeof(LeParameters) == 26 && offsetof(LeParameters, interval) == 10 &&
                   offsetof(LeParameters, widening) == 22,
               "LE parameters");
_Static_assert(sizeof(LeDataLength) == 26 && offsetof(LeDataLength, peer_rx) == 6 &&
                   offsetof(LeDataLength, peer_tx_time) == 16,
               "LE peer data limits");
_Static_assert(sizeof(LeLink) == 304 && offsetof(LeLink, entry) == 44 &&
                   offsetof(LeLink, state) == 52 && offsetof(LeLink, event_count) == 56 &&
                   offsetof(LeLink, procedures) == 64 && offsetof(LeLink, handle) == 112 &&
                   offsetof(LeLink, outstanding) == 124 &&
                   offsetof(LeLink, master_diversifier) == 148 &&
                   offsetof(LeLink, master_iv) == 164 && offsetof(LeLink, control_packet) == 172 &&
                   offsetof(LeLink, on_receive) == 220 && offsetof(LeLink, on_event) == 228 &&
                   offsetof(LeLink, after_event) == 236 &&
                   offsetof(LeLink, response_timer) == 244 && offsetof(LeLink, length) == 276 &&
                   offsetof(LeLink, length.tx) == 284,
               "LE link");

enum { LE_ACL_HEADER = 4 };
enum { LE_ACL_CONTINUATION = 1, LE_ACL_FIRST, LE_CONTROL_LLID };

static inline LeLink *le_link_from_entry(ListHead *entry)
{
    return (LeLink *)((uint8_t *)entry - offsetof(LeLink, entry));
}

/* Only distances 1 through 0x7ffe are future events on this controller. */
enum { LE_EVENT_PAST = 0x7fff };

static inline uint16_t le_event_distance(unsigned instant, unsigned current)
{
    return (uint16_t)(instant - current);
}

extern LeLayer le_layer;
LeLink *le_find(unsigned handle);
void le_send_acl(unsigned handle, const uint8_t *packet, int length);
void le_push_acl(const uint8_t *packet);
void le_deliver_acl(LeLink *link, struct LeReceive *packet);
void le_receive_data(LeLink *link, struct LeReceive *packet);
void le_release_acl(uint8_t *acl);
uint8_t le_instant_passed(uint16_t instant, uint16_t current);

#endif
