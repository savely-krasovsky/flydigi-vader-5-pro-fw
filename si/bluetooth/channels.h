#ifndef SI_CHANNELS_H
#define SI_CHANNELS_H

#include <stddef.h>
#include <stdint.h>

enum { HCI_ACL_FIRST = 0x20, FIRST_DYNAMIC_CID = 0x40, CLASSIC_REPLY_CAPACITY = 100 };
enum { PSM_SDP = 1, PSM_HID_CONTROL = 17, PSM_HID_INTERRUPT = 19 };

typedef struct {
    uint16_t last;
    uint16_t local_sdp, remote_sdp;
    uint16_t remote_control, remote_interrupt;
    uint16_t local_control, local_interrupt;
} Channels;

_Static_assert(sizeof(Channels) == 14 && offsetof(Channels, remote_interrupt) == 8,
               "L2CAP channels");

/* Start a new HID channel pair without clearing the peer's SDP CID.
 * channels_connect() increments the local CID before sending the request. */
static inline void channels_restart(Channels *channels)
{
    channels->last = FIRST_DYNAMIC_CID - 1;
}

/* The dispatcher samples the handle before routing the packet, then
 * retains the ID and the two wire bytes while publishing the header. */
typedef struct {
    uint8_t handle, identifier, argument[2];
} ClassicRequest;

typedef struct SignalPacket SignalPacket;

void channels_reset(void);
void channels_connect(unsigned service);
void channels_configure(unsigned service);
void channels_signal(uint8_t *packet, ClassicRequest request, SignalPacket *reply);

#endif
