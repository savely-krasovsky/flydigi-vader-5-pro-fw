#ifndef SI_LINK_PEER_H
#define SI_LINK_PEER_H

#include "reconstruction/controller.h"
#include "storage/profiles.h"
#include <string.h>

/* The active key and address are separate destinations in controller RAM.
 * Capture the slot once before handing either part to the ROM. */
#define COPY_PEER(source)                                                                          \
    do {                                                                                           \
        const ClassicPeer *selected = (source);                                                    \
        memcpy(controller_workspace()->link_key, selected->link_key,                               \
               sizeof controller_workspace()->link_key);                                           \
        memcpy(controller_workspace()->peer_address, selected->address,                            \
               sizeof controller_workspace()->peer_address);                                       \
    } while (0)

/* The HCI event handler can replace the peer during paging. Read
 * the low two LAP bytes first, then the remaining four address bytes. */
static inline void read_page_address(uint8_t peer[6])
{
    Controller *pad = controller_workspace();
    const volatile uint8_t *address = pad->peer_address;
    uint8_t lap_low = address[5], lap_mid = address[4];
    peer[0] = lap_low;
    peer[1] = lap_mid;

    uint8_t lap_high = address[3], uap = address[2];
    uint8_t nap_low = address[1], nap_high = address[0];
    peer[2] = lap_high;
    peer[3] = uap;
    peer[4] = nap_low;
    peer[5] = nap_high;
}

#endif
