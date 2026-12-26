#ifndef SI_LMP_PAIR_H
#define SI_LMP_PAIR_H

#include "bluetooth/lmp.h"

enum PairingProtocol {
    PAIR_CONFIRM = 0,
    PAIR_OOB = 1,
    PAIR_PASSKEY = 2,
};

void lmp_select_protocol(struct PairingState *pairing);
void lmp_prepare_public_key(LmpConnection *connection);

#endif
