#ifndef SI_LMP_MACHINE_H
#define SI_LMP_MACHINE_H

#include "bluetooth/lmp.h"
#include "bluetooth/lmp_opcode.h"

/* Role changes update the status halfword. During connection setup
 * the controller also tests the authentication flag in its high byte. */
enum { RESTART_AFTER_SWITCH = 1 << 6, AUTHENTICATE_ON_CONNECT = 1 };

enum LmpStage {
    LMP_CONNECT,
    LMP_LOCAL_KEY,
    LMP_REMOTE_KEY,
    LMP_LOCAL_PIN,
    LMP_REMOTE_PIN,
    LMP_LOCAL_SSP,
    LMP_REMOTE_SSP,
    LMP_LOCAL_ENCRYPTION,
    LMP_REMOTE_ENCRYPTION,
    LMP_ENCRYPTED_SWITCH,
    LMP_CONNECTED,
    LMP_CHANGE_KEY,
    LMP_CALCULATE_KEY,
    LMP_REMOTE_SCO,
    LMP_REMOTE_ESCO,
    LMP_DISCONNECT,
};

enum LmpStep {
    LMP_IDLE,
    SEND_FEATURES,
    WAIT_FEATURES,
    SEND_VERSION,
    WAIT_VERSION,
    SEND_EXTENDED_FEATURES,
    WAIT_EXTENDED_FEATURES,
    SEND_CONNECTION = 10,
    WAIT_CONNECTION,
    REQUEST_HOST_ACCEPTANCE,
    SEND_PACKET_TABLE = 14,
    WAIT_PACKET_TABLE,
    SEND_SUPERVISION_TIMEOUT,
    SEND_TIMING = 18,
    WAIT_TIMING,
    SEND_MAX_SLOTS = 21,
    REQUEST_MAX_SLOTS,
    WAIT_MAX_SLOTS,
    REQUEST_LINK_KEY = 25,
    WAIT_LINK_KEY,
    SEND_IO_CAPABILITY,
    WAIT_IO_CAPABILITY,
    REQUEST_PIN,
    SEND_INITIAL_RANDOM,
    WAIT_INITIAL_ACCEPTED,
    SEND_COMBINATION,
    WAIT_COMBINATION,
    SEND_CHALLENGE = 34,
    WAIT_RESPONSE,
    WAIT_CHALLENGE,
    SEND_RESPONSE,
    SEND_ENCRYPTION_MODE,
    WAIT_ENCRYPTION_MODE,
    SEND_KEY_SIZE,
    WAIT_KEY_SIZE,
    SEND_START_ENCRYPTION = 42,
    WAIT_START_ACCEPTED,
    WAIT_MODE_REQUEST,
    ACCEPT_MODE_REQUEST,
    WAIT_KEY_SIZE_REQUEST,
    SEND_PAUSE_ENCRYPTION = 47,
    WAIT_STOP_ENCRYPTION,
    SEND_STOP_ENCRYPTION = 49,
    WAIT_STOP_ACCEPTED,
    WAIT_START_ENCRYPTION = 52,
    WAIT_SETUP_COMPLETE,
    WAIT_PAUSE_ENCRYPTION,
    SEND_ROLE_SWITCH = 58,
    WAIT_SLOT_OFFSET,
    WAIT_SWITCH_ACCEPTED,
    WAIT_SWITCH_COMPLETE,
    WAIT_HOST_CONNECTION,
    WAIT_HOST_ACCEPTED,
    WAIT_AUTHENTICATION,
    WAIT_PIN_REPLY,
    WAIT_IO_CAPABILITY_REPLY,
    WAIT_KEY_HEADER,
    WAIT_KEY_PAYLOAD,
    WAIT_HEADER_ACCEPTED,
    WAIT_PAYLOAD_ACCEPTED,
    WAIT_PAIRING_NUMBER,
    WAIT_NUMBER_ACCEPTED,
    WAIT_PAIRING_CONFIRM,
    WAIT_USER_CONFIRMATION,
    WAIT_PASSKEY,
    WAIT_DHKEY_CHECK = 77,
    WAIT_DHKEY_ACCEPTED,
    WAIT_HOST_ESCO = 79,
    WAIT_ESCO_PARAMETERS,
    WAIT_REMOVE_SCO = 82,
    WAIT_REMOVE_SCO_RESPONSE,
    WAIT_REMOVE_ESCO,
    WAIT_REMOVE_ESCO_RESPONSE,
    SEND_SCO,
    SEND_ESCO,
};

void lmp_set_handler(LmpConnection *connection, LmpHandler handler);
uint8_t lmp_supports_ssp(const LmpConnection *connection);
void lmp_pause_encryption(LmpConnection *connection);
void lmp_stop_encryption(LmpConnection *connection);
void lmp_encryption_enabled(unsigned handle);
void lmp_master_key(LmpConnection *connection, uint8_t opcode);
void lmp_master_pin(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command);
int lmp_master_pair(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const uint32_t *command);
int lmp_master_encrypt(LmpConnection *connection, enum LmpOpcode opcode, unsigned extended,
                       const uint32_t *command);
int lmp_master(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command);
int lmp_slave(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command);
void lmp_decode(LmpConnection *connection, ReceivePacket *packet, uint8_t *opcode,
                uint8_t *extended, uint8_t *reason);
void lmp_start_encryption(LmpConnection *connection);

#endif
