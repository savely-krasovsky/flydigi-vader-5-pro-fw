#ifndef SI_LMP_VOICE_H
#define SI_LMP_VOICE_H

#include "sdk/btctrler/lmp.h"

/* EscoConnection.state */
enum EscoState {
    ESCO_NEGOTIATING_REMOTE = 1,
    ESCO_NEGOTIATING_LOCAL,
    ESCO_ACCEPTED,
    ESCO_FAILED,
    ESCO_STOPPING,
};

/* The packet types of LMP_SCO_link_req */
enum ScoPacketType { SCO_HV1, SCO_HV2, SCO_HV3 };

/* Slots between two packets that hold 30 bytes each of a 64 kbit/s stream. */
enum { SCO_HV3_INTERVAL = 6 };

void lmp_receive_sco(LmpConnection *connection, const uint8_t *payload);
void lmp_receive_esco(LmpConnection *connection, const uint8_t *payload);

#endif
