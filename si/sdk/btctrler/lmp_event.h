#ifndef SI_LMP_EVENT_H
#define SI_LMP_EVENT_H

#include "sdk/btctrler/lmp.h"

typedef enum {
    LINK_OPEN = 1,
    LINK_HCI_EVENT,
    LINK_TIMEOUT,
    LINK_ROLE_CHANGE,
    LINK_PACKET_RECEIVED,
    LINK_LIMIT_SLOTS,
    LINK_LIMIT_PEERS,
    LINK_ENCRYPTION_STOP, /* LMP_stop_encryption_req went out. Nothing handles it. */
    LINK_VOICE_OPEN,
    LINK_PACKET_SENT,
    LINK_POWER_REQUEST,
    LINK_DETACH = 13,
} LinkEvent;

void lmp_event(const uint32_t *arguments);
void lmp_limit_peers(LmpConnection *connection, uint8_t slots);
void lmp_limit_slots(LmpConnection *connection, uint8_t slots);
void lmp_voice_stop(LmpConnection *connection, uint8_t reason);
void lmp_key_request(RadioLink *link);
void lmp_key_notification(LmpConnection *connection);

#endif
