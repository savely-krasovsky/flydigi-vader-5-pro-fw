#ifndef SI_ACKNOWLEDGE_H
#define SI_ACKNOWLEDGE_H

#include "switch/subcommand.h"

void switch_reply_input(SwitchReplyPacket *packet);
void switch_acknowledge(void);

#endif
