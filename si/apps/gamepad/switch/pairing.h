#ifndef SI_SWITCH_PAIRING_H
#define SI_SWITCH_PAIRING_H

#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/subcommand.h"

/* Answer one step of the manual pairing. */
void switch_pair(SwitchSession *session, SwitchReplyPacket *packet,
                 const SwitchPairingRequest *request);

#endif
