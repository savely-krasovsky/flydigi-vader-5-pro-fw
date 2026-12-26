#ifndef SI_BLUETOOTH_LMP_H
#define SI_BLUETOOTH_LMP_H

#include <stdarg.h>
#include <stdbool.h>
#include "bluetooth/baseband.h"
#include "system/semaphore.h"

typedef struct LmpConnection LmpConnection;

typedef struct {
    uint8_t handle;
    uint8_t lt_address : 4;
    uint8_t twin_address : 4;
    uint8_t timing, offset, interval, window;
    uint8_t tx_type, rx_type, air_mode, negotiation;
    uint16_t tx_length, rx_length;
} EscoParameters;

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
        uint8_t key[16];
        struct {
            uint32_t length;
            uint8_t data[16];
        } pin;
        struct {
            uint32_t capability, oob, authentication;
        } io;
        struct {
            uint32_t maximum, minimum, attempts, timeout;
        } sniff;
    };
} LmpRequest;

_Static_assert(sizeof(LmpRequest) == 24 && offsetof(LmpRequest, pin.data) == 8,
               "Link control request");

struct LmpConnection {
    uint8_t transaction, error, capability, sniff_timer;
    uint8_t detaching, early_remove, audio_open, rx_full;
    uint8_t busy, codec;
    uint16_t timer, audio_timer, audio_channel;
    uint32_t audio_discard;
    char *remote_name;
    Semaphore *audio_ready;
    ReceivePacket *fragment;
    ListHead pending_acl;
    uint8_t stage, step, role, switch_role, suspend, policy;
    uint8_t cipher_offset[12], link_key[16];
    uint8_t key_size, mode, mode_sync, esco_state, encryption;
    uint32_t state;
    uint32_t options;
    uint16_t handle;
    uint8_t features[8], extended_features[16];
    RadioLink *link;
    struct SniffConnection *sniff;
    EscoConnection *esco;
    struct EncryptionState *cipher;
    struct RoleSwitch *role_switch;
    struct PairingState *pairing;
    int (*role_handler)(LmpConnection *connection, ReceivePacket *packet,
                        const LmpRequest *request);
};

_Static_assert(sizeof(EscoParameters) == 14 && sizeof(EscoConnection) == 28 &&
                   offsetof(EscoConnection, parameters) == 6 &&
                   offsetof(EscoConnection, owner) == 24,
               "eSCO");
_Static_assert(sizeof(LmpConnection) == 144 && offsetof(LmpConnection, audio_ready) == 24 &&
                   offsetof(LmpConnection, fragment) == 28 &&
                   offsetof(LmpConnection, pending_acl) == 32 &&
                   offsetof(LmpConnection, stage) == 40 && offsetof(LmpConnection, role) == 42 &&
                   offsetof(LmpConnection, state) == 80 && offsetof(LmpConnection, handle) == 88 &&
                   offsetof(LmpConnection, link) == 116 && offsetof(LmpConnection, esco) == 124 &&
                   offsetof(LmpConnection, pairing) == 136 &&
                   offsetof(LmpConnection, role_handler) == 140,
               "Link manager connection");

enum { DETACH_SENT = 1 << 3 };
extern LmpConnection connections[BR_EDR_LINKS];

void lmp_reset_connections(void);
void lmp_event(const uint32_t *arguments);
void lmp_command(const uint32_t *arguments);
void lmp_connection_command(const uint32_t *arguments);
void lmp_format_packet(TransmitPacket *packet, const char *format, va_list args);
void lmp_request(LmpConnection *connection, const char *format, ...);
void lmp_response(LmpConnection *connection, const char *format, ...);
void lmp_process(LmpConnection *connection, ReceivePacket *packet, const LmpRequest *request);
void lmp_request_name(LmpConnection *connection);
void lmp_request_features(LmpConnection *connection);
void lmp_request_version(LmpConnection *connection);
void lmp_request_extended_features(LmpConnection *connection);
void lmp_read_version(unsigned handle);
int classic_disconnect(unsigned handle, uint8_t reason);
void lmp_detach(LmpConnection *connection, uint8_t reason);
void lmp_setup_complete(LmpConnection *connection);
LmpConnection *lmp_find(RadioLink *link);
LmpConnection *lmp_by_address(const uint8_t *address);
LmpConnection *lmp_by_handle(unsigned handle);
LmpConnection *lmp_by_esco(unsigned handle);
void lmp_send_acl(const uint8_t *packet, unsigned size);
bool lmp_has_esco(void);
bool lmp_active_esco(void);
bool lmp_detach_idle(void);

#endif
