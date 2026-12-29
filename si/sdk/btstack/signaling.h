#ifndef SI_SIGNALING_H
#define SI_SIGNALING_H

#include "sdk/btstack/acl_reply.h"
#include "include_lib/btstack/channels.h"
#include <stdint.h>

void channels_signal(uint8_t *packet, ClassicRequest request, SignalPacket *reply);

#endif
