#ifndef SI_SIGNALING_H
#define SI_SIGNALING_H

#include "bluetooth/acl_reply.h"
#include "bluetooth/channels.h"
#include <stdint.h>

/* The octets of a link key that stands for a peer without one. */
enum { NO_LINK_KEY = 1 };

void channels_signal(uint8_t *packet, ClassicRequest request, SignalPacket *reply);

#endif
