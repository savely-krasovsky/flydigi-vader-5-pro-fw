#ifndef SI_SNIFF_H
#define SI_SNIFF_H

#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct SniffConnection {
    uint8_t state, negotiations;
    int8_t wake_offset;
    uint8_t timer, timing;
    uint16_t offset, interval, attempts, timeout;
    uint16_t maximum_latency, minimum_remote_timeout, minimum_local_timeout;
    uint32_t remote_timeout, local_timeout, wake_instant;
} SniffConnection;

_Static_assert(sizeof(SniffConnection) == 32 && offsetof(SniffConnection, timer) == 3 &&
                   offsetof(SniffConnection, offset) == 6 &&
                   offsetof(SniffConnection, interval) == 8 &&
                   offsetof(SniffConnection, timeout) == 12,
               "Sniff parameters");

/* LmpConnection.mode, with the codes of the HCI mode change event. */
enum { MODE_ACTIVE = 0, MODE_SNIFF = 2 };

extern uint8_t active_sniff_links;
extern LmpConnection *primary_sniff, *secondary_sniff;
uint8_t sniff_primary(LmpConnection *connection);
void sniff_refused(LmpConnection *connection);
void unsniff_refused(LmpConnection *connection);
uint8_t sniff_allowed(LmpConnection *connection);
SniffConnection *sniff_open(LmpConnection *connection);
void sniff_request(LmpConnection *connection, uint16_t interval, uint16_t attempts,
                   uint16_t timeout);
void sniff_close(LmpConnection *connection, bool resume);
/* Close sniff mode and report active mode to the host. */
void sniff_end(LmpConnection *connection, bool resume);
void sniff_stopped(LmpConnection *connection);
void sniff_detach(LmpConnection *connection);
void sniff_peer_exit(LmpConnection *connection);

void sniff_begin(void *context);

#endif
