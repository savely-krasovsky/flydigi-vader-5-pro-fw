#ifndef SI_LINK_PEER_H
#define SI_LINK_PEER_H

#include "reconstruction/ram.h"
#include "storage/profiles.h"
#include <string.h>

/* Startup and reconnect use the same slot choice. Modes without a
 * Classic slot retain the previously selected peer. */
static inline void copy_peer(const ClassicPeer *peer)
{
    memcpy(controller.link_key, peer->link_key, sizeof controller.link_key);
    memcpy(controller.peer_address, peer->address, sizeof controller.peer_address);
}

#endif
