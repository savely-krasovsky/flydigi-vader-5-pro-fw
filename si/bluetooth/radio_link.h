#ifndef SI_RADIO_LINK_H
#define SI_RADIO_LINK_H

#include "bluetooth/baseband.h"

typedef struct RadioRoleSwitch {
    uint16_t slot_offset;
    uint8_t timeout;
    struct Page *page;
    struct PageScan *scan;
} RadioRoleSwitch;

_Static_assert(sizeof(RadioRoleSwitch) == 12 && offsetof(RadioRoleSwitch, timeout) == 2 &&
                   offsetof(RadioRoleSwitch, page) == 4 && offsetof(RadioRoleSwitch, scan) == 8,
               "Radio role switch");

extern const int8_t gain_offset[33];
/* The low six bits count down from -1 dBm before gain correction.
 * The next byte contains the receiver's six-bit gain index. */
static inline int8_t radio_rssi(unsigned reading)
{
    return -1 - (int)(reading & 63) - gain_offset[(reading >> 8) & 63];
}

enum LinkPowerAdjustment radio_frame_agc(const RadioFrame *frame);
void radio_track_rx(RadioLink *link);
void radio_receive_frame(RadioFrame *frame);
void radio_receive_limit(unsigned index, uint8_t percent);
extern const ActivityOps connection_ops;
void radio_sync_rx(RadioLink *link);
void radio_refresh_supervision(RadioLink *link);
void radio_link_release(RadioLink *link);

#endif
