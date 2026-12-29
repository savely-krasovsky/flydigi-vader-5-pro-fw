#ifndef SI_SWITCH_PAIRING_H
#define SI_SWITCH_PAIRING_H

#include "switch/session.h"
#include "switch/subcommand.h"

/* Answer one step of the manual pairing. */
void switch_pair(SwitchSession *session, SwitchReplyPacket *packet,
                 const SwitchPairingRequest *request);

#endif
