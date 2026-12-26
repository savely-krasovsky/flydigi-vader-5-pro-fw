#ifndef SI_LMP_PAIR_H
#define SI_LMP_PAIR_H

#include "bluetooth/lmp.h"

enum PairingProtocol {
    PAIR_CONFIRM = 0,
    PAIR_OOB = 1,
    PAIR_PASSKEY = 2,
};

enum PairingAction {
    PAIR_REJECT,
    PAIR_CHECK,
    PAIR_NEXT_ROUND,
    PAIR_ASK_USER,
};

extern const char pairing_number_fields[];
void lmp_local_check(LmpConnection *connection, uint8_t output[16]);
void lmp_accept_check(LmpConnection *connection);
bool lmp_verify_check(LmpConnection *connection, const uint8_t *payload);
void lmp_request_check(LmpConnection *connection);
enum PairingAction lmp_verify_number(LmpConnection *connection);
void lmp_select_protocol(struct PairingState *pairing);
void lmp_prepare_public_key(LmpConnection *connection);

#endif
