#ifndef SI_RADIO_LINK_H
#define SI_RADIO_LINK_H

#include "sdk/btctrler/baseband.h"
#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/radio_frame.h"

/* Page.substate and PageScan.substate during a role switch. */
enum { ROLE_PAGE_ACK = 0, ROLE_PAGE_REPLY = 1, ROLE_PAGE_DONE = 2 };
enum { ROLE_SCAN_FHS = 0, ROLE_SCAN_POLL = 1, ROLE_SCAN_DONE = 2 };

/* RadioRoleSwitch.timeout: what the next alarm does. */
enum RoleTimeout { ROLE_GIVE_UP = 0, ROLE_RETRY = 1, ROLE_LISTEN_AGAIN = 2 };

/* The clock error of a new link is the mean of this many packets. */
enum { FREQUENCY_SAMPLES = 60 };

typedef struct RadioRoleSwitch {
    uint16_t slot_offset;
    uint8_t timeout;
    struct Page *page;
    struct PageScan *scan;
} RadioRoleSwitch;

_Static_assert(sizeof(RadioRoleSwitch) == 12 && offsetof(RadioRoleSwitch, timeout) == 2 &&
                   offsetof(RadioRoleSwitch, page) == 4 && offsetof(RadioRoleSwitch, scan) == 8,
               "Radio role switch");

/* The low six bits count down from -1 dBm before gain correction.
 * The next byte contains the receiver's six-bit gain index. */
static inline int8_t radio_rssi(unsigned reading)
{
    return (int8_t)(-1 - (int)(reading & 63) - gain_offset[(reading >> 8) & 63]);
}

void radio_open_link(RadioFrame *frame, const FhsInfo *remote, unsigned role, int16_t bit_offset);
void radio_receive_limit(unsigned index, uint8_t percent);
extern const ActivityOps connection_ops;
void radio_refresh_supervision(RadioLink *link);
void radio_link_release(RadioLink *link);

#endif
