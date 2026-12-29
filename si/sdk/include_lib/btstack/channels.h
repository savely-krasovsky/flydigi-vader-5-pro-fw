#ifndef SI_CHANNELS_H
#define SI_CHANNELS_H

#include <stddef.h>
#include <stdint.h>

/* HCI_ACL_FIRST is the flag of a first fragment, in the high byte of the handle.
 * When the CIDs of this side no longer fit a byte, they go on at RESTART_CID. */
enum {
    HCI_ACL_FIRST = 0x20,
    FIRST_DYNAMIC_CID = 0x40,
    RESTART_CID = 0x44,
    CLASSIC_REPLY_CAPACITY = 100
};
enum { PSM_SDP = 1, PSM_HID_CONTROL = 17, PSM_HID_INTERRUPT = 19 };

typedef struct {
    uint16_t last;
    uint16_t local_sdp, remote_sdp;
    uint16_t remote_control, remote_interrupt;
    uint16_t local_control, local_interrupt;
} Channels;

_Static_assert(sizeof(Channels) == 14 && offsetof(Channels, remote_interrupt) == 8,
               "L2CAP channels");

/* The next channel gets the first number again. The CIDs of the peer stay. */
static inline void channels_restart(Channels *channels)
{
    channels->last = FIRST_DYNAMIC_CID - 1;
}

/* Fields of a packet as it arrived. classic_session can change while the packet is
 * handled. For a signal, argument is the first word of its value. */
typedef struct {
    uint8_t handle, identifier, argument[2];
} ClassicRequest;

typedef struct SignalPacket SignalPacket;

void channels_reset(void);
void channels_open_hid(void);
void channels_connect(unsigned service);
void channels_configure(unsigned service);
/* The CID of the peer for a service, as it is in a packet, or NULL. */
const uint8_t *channels_remote(unsigned service);

#endif
