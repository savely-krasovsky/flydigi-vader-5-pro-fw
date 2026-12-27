#ifndef SI_LINK_PEER_H
#define SI_LINK_PEER_H

#include "reconstruction/ram.h"
#include "storage/profiles.h"
#include <string.h>

/* The active key and address are separate destinations in controller RAM.
 * Capture the slot once before handing either part to the ROM. */
#define COPY_PEER(source)                                                                          \
    do {                                                                                           \
        const ClassicPeer *selected = (source);                                                    \
        memcpy(controller.link_key, selected->link_key, sizeof controller.link_key);               \
        memcpy(controller.peer_address, selected->address, sizeof controller.peer_address);        \
    } while (0)

#endif
