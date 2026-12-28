#ifndef SI_BLUETOOTH_LMP_H
#define SI_BLUETOOTH_LMP_H

#include "bluetooth/baseband.h"
#include "bluetooth/voice.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct LmpConnection LmpConnection;

typedef struct {
    uint8_t handle, state, link_type, reserved, reason, timer;
    EscoParameters parameters;
    const struct EscoCodec *codec;
    LmpConnection *owner;
} EscoConnection;

typedef struct {
    uint32_t opcode;
    union {
        uint32_t option;
        uint8_t key[16], passkey[4];
        struct {
            uint32_t length;
            uint8_t data[16];
        } pin;
        struct {
            uint32_t capability, oob, authentication;
        } io;
        struct {
            uint32_t tx_bandwidth, rx_bandwidth;
            uint8_t setting[2];
            uint16_t max_latency, packet_types;
            uint8_t retransmission_effort;
        } voice;
        struct {
            uint32_t maximum, minimum, attempts, timeout;
        } sniff;
    };
} LmpRequest;

_Static_assert(sizeof(LmpRequest) == 24 && offsetof(LmpRequest, opcode) == 0 &&
                   offsetof(LmpRequest, passkey) == 4 && offsetof(LmpRequest, pin.data) == 8 &&
                   offsetof(LmpRequest, voice.setting) == 12 &&
                   offsetof(LmpRequest, voice.max_latency) == 14,
               "Link control request");

/* The role machine receives the command word by reference. Host commands
 * point at the first member of a complete LmpRequest. Incoming packets
 * share one zero word for the duration of the receive loop. */
typedef int (*LmpHandler)(LmpConnection *connection, ReceivePacket *packet,
                          const uint32_t *command);

/* Only commands carrying parameters have a containing request.
 * Access the opcode through the borrowed word until dispatch selects
 * a host operation with a payload. */
static inline const LmpRequest *lmp_host_request(const uint32_t *command)
{
    return (const LmpRequest *)command;
}

/* Bits of PairingState.state. Nothing reads them. */
enum { PAIRING_REMOTE = 1 << 2, PAIRING_COMMITTED = 1 << 4 };

struct PairingState {
    uint8_t local_capability, local_oob, local_authentication, local_key_size;
    uint8_t local_key[48], local_random[16], local_commitment[16], shared_key[24];
    uint8_t remote_capability, remote_oob, remote_authentication, remote_key_size;
    uint8_t remote_key[48], remote_random[16], remote_commitment[16];
    uint8_t major_type, minor_type, length, state, protocol, passkey_bit;
    uint8_t local_confirm, remote_confirm;
    uint32_t passkey;
    void *workspace;
};

_Static_assert(sizeof(struct PairingState) == 208 &&
                   offsetof(struct PairingState, shared_key) == 84 &&
                   offsetof(struct PairingState, remote_key) == 112 &&
                   offsetof(struct PairingState, major_type) == 192 &&
                   offsetof(struct PairingState, protocol) == 196 &&
                   offsetof(struct PairingState, passkey) == 200 &&
                   offsetof(struct PairingState, workspace) == 204,
               "Pairing workspace");

typedef struct {
    uint8_t stage, step;
} LmpPhase;

struct LmpConnection {
    uint8_t transaction, error, capability, sniff_timer;
    uint8_t detaching, early_remove, audio_open, rx_full;
    uint8_t busy, codec;
    uint16_t timer, encryption_timer, audio_channel;
    uint16_t audio_packet_size, audio_discard;
    char *remote_name;
    Semaphore *audio_ready;
    ReceivePacket *fragment;
    ListHead pending_acl;
    struct {
        union {
            LmpPhase phase;
            struct {
                uint8_t stage, step;
            };
        };
        uint8_t role /* 0 is the master, 1 the slave */, switch_role, suspend, policy;
        uint8_t cipher_offset[12], link_key[16];
        uint8_t key_size, mode, mode_sync, esco_state;
        /* Role changes and completion update both bytes together. */
        union {
            uint16_t encryption_status;
            struct {
                uint8_t encryption, encryption_flags;
            };
        };
        uint32_t state;
        uint8_t accuracy_retries;
    };
    uint16_t handle;
    uint8_t features[8], extended_features[16];
    RadioLink *link;
    struct SniffConnection *sniff;
    EscoConnection *esco;
    struct EncryptionState *cipher;
    struct RoleSwitch *role_switch;
    struct PairingState *pairing;
    LmpHandler role_handler;
};

_Static_assert(sizeof(EscoConnection) == 28 && offsetof(EscoConnection, parameters) == 6 &&
                   offsetof(EscoConnection, owner) == 24,
               "eSCO");
_Static_assert(
    sizeof(LmpConnection) == 144 && offsetof(LmpConnection, audio_packet_size) == 16 &&
        offsetof(LmpConnection, audio_discard) == 18 &&
        offsetof(LmpConnection, audio_ready) == 24 && offsetof(LmpConnection, fragment) == 28 &&
        offsetof(LmpConnection, pending_acl) == 32 && sizeof(LmpPhase) == 2 &&
        offsetof(LmpConnection, phase) == 40 && offsetof(LmpConnection, stage) == 40 &&
        offsetof(LmpConnection, step) == 41 && offsetof(LmpConnection, role) == 42 &&
        offsetof(LmpConnection, encryption_status) == 78 &&
        offsetof(LmpConnection, encryption) == 78 &&
        offsetof(LmpConnection, encryption_flags) == 79 && offsetof(LmpConnection, state) == 80 &&
        offsetof(LmpConnection, accuracy_retries) == 84 && offsetof(LmpConnection, handle) == 88 &&
        offsetof(LmpConnection, link) == 116 && offsetof(LmpConnection, esco) == 124 &&
        offsetof(LmpConnection, pairing) == 136 && offsetof(LmpConnection, role_handler) == 140,
    "Link manager connection");

/* Bits of LmpConnection.state. The controller sets SETUP_RECEIVED and never
 * reads it. */
enum {
    CONNECTING = 1 << 0,
    CONNECTED = 1 << 1,
    SETUP_SENT = 1 << 2,
    DETACH_SENT = 1 << 3,
    AUTHENTICATED = 1 << 4,
    ROLE_SWITCH_PENDING = 1 << 5,
    SETUP_RECEIVED = 1 << 6,
    TIMING_SENT = 1 << 8,
    ROLE_SWITCH_DONE = 1 << 13,
    CONNECTION_ACCEPTED = 1 << 14,
    NAME_ONLY = 1 << 21,
};

/* Bits of LmpConnection.policy, as in the HCI link policy settings. */
enum { POLICY_ROLE_SWITCH = 1 << 0, POLICY_SNIFF = 1 << 2 };

/* Bits of RadioLink.acl_enabled. User packets wait while ACL_PAUSED is set. */
enum { ACL_ENABLED = 1 << 0, ACL_PAUSED = 1 << 1 };

/* The time that a detach gets to go out before the link is released. */
enum { LMP_DETACH_TICKS = 20 };

extern LmpConnection connections[BR_EDR_LINKS];

void lmp_reset_connections(void);
void lmp_request(LmpConnection *connection, const char *format, ...);
void lmp_response(LmpConnection *connection, const char *format, ...);
void lmp_request_features(LmpConnection *connection);
void lmp_request_version(LmpConnection *connection);
void lmp_request_extended_features(LmpConnection *connection);
void lmp_read_version(unsigned handle);
void lmp_detach(LmpConnection *connection, uint8_t reason);
void lmp_setup_complete(LmpConnection *connection);
LmpConnection *lmp_find(RadioLink *link);
uint8_t lmp_has_esco(void);
bool lmp_active_esco(void);

void lmp_dump(void);
void *lmp_malloc(unsigned size);

EscoConnection *lmp_esco_open(LmpConnection *connection);

#endif
