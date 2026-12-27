#ifndef SI_SNIFF_H
#define SI_SNIFF_H

#include "bluetooth/lmp.h"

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

enum { HCI_COMMAND_DISALLOWED = 12, HCI_MODE_CHANGE = 20 };
extern LmpConnection *primary_sniff, *secondary_sniff;
uint8_t sniff_primary(LmpConnection *connection);
void sniff_refused(LmpConnection *connection);
void unsniff_refused(LmpConnection *connection);
uint8_t sniff_allowed(LmpConnection *connection);
SniffConnection *sniff_open(LmpConnection *connection);
uint16_t sniff_next(LmpConnection *connection);
uint16_t sniff_separation(LmpConnection *first, LmpConnection *second);
void sniff_request(LmpConnection *connection, uint16_t interval, uint16_t attempts,
                   uint16_t timeout);
void sniff_close(LmpConnection *connection, bool resume);
void sniff_detach(LmpConnection *connection);
void sniff_exit(LmpConnection *connection);
void sniff_peer_request(LmpConnection *connection, const uint8_t *parameters);
void sniff_peer_exit(LmpConnection *connection);
void sniff_request_exit(LmpConnection *connection);
void mode_change(unsigned mode, unsigned handle, unsigned interval);

#endif
