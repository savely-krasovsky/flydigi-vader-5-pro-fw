#ifndef SI_SIGNALING_H
#define SI_SIGNALING_H

#include "bluetooth/acl_reply.h"
#include "bluetooth/channels.h"
#include <stdint.h>

void channels_signal(uint8_t *packet, ClassicRequest request, SignalPacket *reply);

#endif
