#ifndef SI_ACKNOWLEDGE_H
#define SI_ACKNOWLEDGE_H

#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/switch/subcommand.h"

void switch_reply_input(SwitchReplyPacket *packet);
void switch_acknowledge(SwitchSession *session);

#endif
