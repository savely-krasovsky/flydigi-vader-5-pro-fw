#ifndef SI_CHANNELS_H
#define SI_CHANNELS_H

#include <stddef.h>
#include <stdint.h>

enum { HCI_ACL_FIRST = 0x20 };
enum { PSM_SDP = 1, PSM_HID_CONTROL = 17, PSM_HID_INTERRUPT = 19 };

typedef struct {
    uint16_t last;
    uint16_t local_sdp, remote_sdp;
    uint16_t remote_control, remote_interrupt;
    uint16_t local_control, local_interrupt;
} Channels;

_Static_assert(sizeof(Channels) == 14 && offsetof(Channels, remote_interrupt) == 8,
               "L2CAP channels");

void channels_reset(void);
void channels_connect(unsigned service);
void channels_configure(unsigned service);
void channels_signal(uint8_t *packet);

#endif
