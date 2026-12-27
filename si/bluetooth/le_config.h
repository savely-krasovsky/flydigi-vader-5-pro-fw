#ifndef SI_LE_CONFIG_H
#define SI_LE_CONFIG_H

#include "base/list.h"
#include "bluetooth/le_radio.h"
#include <stddef.h>
#include <stdint.h>

/* HCI command fields stay in wire order until the link procedure runs.
 * Several of the 16-bit fields start on odd addresses. */
typedef struct {
    uint8_t handle[2], interval_min[2], interval_max[2], latency[2], timeout[2];
    uint8_t event_min[2], event_max[2];
} LeConnectionUpdate;

typedef struct {
    uint8_t handle[2], random[8], diversifier[2], key[16];
} LeStartEncryption;

typedef struct {
    uint8_t handle[2], key[16];
} LeKeyReply;

typedef struct {
    uint8_t handle[2], octets[2], time[2];
} LeLengthRequest;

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
    uint8_t channels[5], feature_handle[2];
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
void le_set_public_address(void);
void le_accept_init(void);
const LeAddress *le_accepted(unsigned kind, const uint8_t address[6]);
void le_accept_add(const uint8_t *parameters);
int le_accept_remove(const uint8_t *parameters);
int le_read_channels(uint8_t channels[5], const uint8_t *parameters);

enum { LE_MAX_TIME_US = 2120 };

/* Writes change the suggested pair. Reset clamps each field independently
 * and installs the resulting pair for new connections. */
typedef struct {
    uint16_t suggested_octets, suggested_time;
    uint16_t initial_octets, initial_time;
} LeDefaultLength;

_Static_assert(sizeof(LeDefaultLength) == 8 && offsetof(LeDefaultLength, suggested_time) == 2 &&
                   offsetof(LeDefaultLength, initial_octets) == 4 &&
                   offsetof(LeDefaultLength, initial_time) == 6,
               "LE TX defaults");
extern LeDefaultLength le_default_length;
void le_write_default_length(const uint8_t *parameters);

#endif
