#ifndef SI_LMP_PAIR_ROLE_H
#define SI_LMP_PAIR_ROLE_H

#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"

/* PairingState.local_confirm and remote_confirm. Zero means no answer yet. */
enum { CONFIRMED = 's', DECLINED = 'f' };

/* The parts of simple pairing that both roles share. A step that is returned is
 * the one to wait in next. */
enum LmpStep lmp_send_key_header(LmpConnection *connection);
enum LmpStep lmp_accept_key_header(LmpConnection *connection);
enum LmpStep lmp_send_first_fragment(LmpConnection *connection);
/* Returns true after the last fragment. */
bool lmp_send_next_fragment(LmpConnection *connection);
void lmp_derive_link_key(LmpConnection *connection);
void lmp_finish_pairing(LmpConnection *connection);
void lmp_pairing_complete(LmpConnection *connection, int status);
void lmp_reject_pairing(LmpConnection *connection, enum LmpOpcode opcode);

#endif
