#ifndef SI_LE_CONFIG_H
#define SI_LE_CONFIG_H

#include "base/list.h"
#include "bluetooth/le_radio.h"
#include <stddef.h>
#include <stdint.h>

/* Incoming HCI handles and the pending version and disconnect handles
 * may start at an odd address. The controller is little-endian. */
#define LE_COMMAND_HANDLE(bytes) ((bytes)[0] | (bytes)[1] << 8)

typedef struct {
    uint8_t handle[2], interval_min[2], interval_max[2], latency[2], timeout[2];
    uint8_t event_min[2], event_max[2];
} LeConnectionUpdate;

typedef struct {
    uint8_t handle[2], random[8], diversifier[2], key[16];
} LeStartEncryption;

typedef struct {
    uint16_t handle;
    uint8_t key[16];
} LeKeyReply;

/* The saved length request starts at byte 141 of the controller state. */
typedef struct {
    uint16_t handle, octets, time;
} __attribute__((packed)) LeLengthRequest;

_Static_assert(sizeof(LeKeyReply) == 18 && offsetof(LeKeyReply, key) == 2, "LE key reply");
_Static_assert(sizeof(LeLengthRequest) == 6 && offsetof(LeLengthRequest, octets) == 2 &&
                   offsetof(LeLengthRequest, time) == 4,
               "LE data length command");

typedef struct {
    uint8_t event_mask[8], public_address[6], random_address[6], advertising;
    uint8_t peer_features[8], peer_version;
    uint16_t peer_company, peer_subversion;
    uint8_t features[8], version_info[8], version;
    uint16_t manufacturer, subversion;
    uint8_t supported_states[8], acl_packets;
    uint16_t acl_size;
    int8_t tx_power;
    LeConnectionUpdate update;
    uint8_t channels[5];
    uint16_t feature_handle;
    LeStartEncryption encryption;
    LeKeyReply key_reply;
    uint8_t key_reject_handle[2], parameter_reject_handle[2], parameter_reject_reason;
    LeLengthRequest length;
    uint8_t accept_capacity;
    ListHead accept_list;
    uint8_t resolution_enabled, resolving_capacity;
    ListHead resolving_list;
} LeInfo;

_Static_assert(sizeof(LeInfo) == 168 && offsetof(LeInfo, features) == 34 &&
                   offsetof(LeInfo, version) == 50 && offsetof(LeInfo, acl_size) == 66 &&
                   offsetof(LeInfo, update) == 69 && offsetof(LeInfo, feature_handle) == 88 &&
                   offsetof(LeInfo, encryption) == 90 && offsetof(LeInfo, key_reply) == 118 &&
                   offsetof(LeInfo, length) == 141 && offsetof(LeInfo, accept_list) == 148 &&
                   offsetof(LeInfo, resolving_list) == 160,
               "LE controller parameters");

extern LeInfo le_info;
extern uint8_t le_accept_count;
void le_set_public_address(const uint8_t address[6]);
void le_accept_init(void);
const LeAddress *le_accepted(unsigned kind, const uint8_t address[6]);
void le_accept_add(const uint8_t *parameters);
uint8_t le_accept_remove(const uint8_t *parameters);
uint8_t le_read_channels(uint8_t channels[5], const uint8_t *parameters);

enum { LE_MAX_TIME_US = 2120 };

/* Writes change the suggested pair. Reset clamps each field independently
 * and installs the resulting pair for new connections. */
extern uint16_t le_suggested_tx_octets, le_suggested_tx_time;
extern uint16_t le_initial_tx_octets, le_initial_tx_time;
void le_write_default_length(const uint8_t *parameters);

#endif
