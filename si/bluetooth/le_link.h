#ifndef SI_LE_LINK_H
#define SI_LE_LINK_H

#include "bluetooth/le_radio.h"
#include "bluetooth/packet_pool.h"
#include "bluetooth/worker.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t access[4], crc[3], window;
    uint16_t window_offset, interval, latency, timeout;
    uint8_t channels[5], hop_and_accuracy;
    uint16_t widening, widening_offset;
} LeParameters;

/* LeParameters.hop_and_accuracy */
enum { LE_HOP_BITS = 31, LE_ACCURACY_SHIFT = 5 };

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

/* LeLink.state. The first two are the state of the radio in a connection
 * and the last is LE_CLOSED. */
enum { LE_ESTABLISHING = 6, LE_ESTABLISHED = 7, LE_TERMINATED = 8 };

/* LeLink.role, as HCI has it. */
enum { LE_ROLE_CENTRAL, LE_ROLE_PERIPHERAL };

/* The connection handles begin here. LeLayer.handles has a bit for each. */
enum { LE_HANDLE_BASE = 0x50, LE_HANDLES = 16 };

/* The supervision timeout is in units of 10 ms. */
enum { LE_TIMEOUT_MS = 10 };

/* What a link can do before the peers exchanged their limits, and what this
 * controller can do at most. */
enum { LE_MIN_PAYLOAD = 27, LE_MIN_TIME_US = 328, LE_MAX_TIME_US = 2120 };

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

_Static_assert(sizeof(LeLayer) == 44 && offsetof(LeLayer, links) == 36, "LE link registry");
_Static_assert(sizeof(LeTransfer) == 12 && offsetof(LeTransfer, fragments) == 8, "ACL accounting");
/* CONNECT_IND supplies the LLData prefix. Window widening is local. */
_Static_assert(offsetof(LeParameters, access) == 0 && offsetof(LeParameters, crc) == 4 &&
                   offsetof(LeParameters, window) == 7 &&
                   offsetof(LeParameters, window_offset) == 8 &&
                   offsetof(LeParameters, interval) == 10 &&
                   offsetof(LeParameters, latency) == 12 && offsetof(LeParameters, timeout) == 14 &&
                   offsetof(LeParameters, channels) == 16 &&
                   offsetof(LeParameters, hop_and_accuracy) == 21,
               "CONNECT_IND LLData");
_Static_assert(offsetof(LeParameters, widening) == 22 &&
                   offsetof(LeParameters, widening_offset) == 24 && sizeof(LeParameters) == 26,
               "LE window widening");
_Static_assert(sizeof(LeDataLength) == 26 && offsetof(LeDataLength, peer_rx) == 6 &&
                   offsetof(LeDataLength, peer_tx_time) == 16,
               "LE peer data limits");
_Static_assert(sizeof(LeLink) == 304 && offsetof(LeLink, parameters) == 18 &&
                   offsetof(LeLink, entry) == 44 && offsetof(LeLink, state) == 52 &&
                   offsetof(LeLink, event_count) == 56 && offsetof(LeLink, procedures) == 64 &&
                   offsetof(LeLink, handle) == 112 && offsetof(LeLink, outstanding) == 124 &&
                   offsetof(LeLink, master_diversifier) == 148 &&
                   offsetof(LeLink, master_iv) == 164 && offsetof(LeLink, control_packet) == 172 &&
                   offsetof(LeLink, on_receive) == 220 && offsetof(LeLink, on_event) == 228 &&
                   offsetof(LeLink, after_event) == 236 &&
                   offsetof(LeLink, response_timer) == 244 && offsetof(LeLink, length) == 276 &&
                   offsetof(LeLink, length.tx) == 284,
               "LE link");

enum { LE_ACL_HEADER = 4, LE_ACL_FLAGS_SHIFT = 4 };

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

LeLink *le_find(unsigned handle);
void le_send_acl(unsigned handle, const uint8_t *packet, int length);
void le_push_acl(const uint8_t *packet);
void le_deliver_acl(LeLink *link, struct LeReceive *packet);
void le_receive_data(LeLink *link, struct LeReceive *packet);
void le_release_acl(uint8_t *acl);
uint8_t le_instant_passed(uint16_t instant, uint16_t current);
void le_reset(void);

#endif
