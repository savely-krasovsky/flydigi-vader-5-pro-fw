#ifndef SI_LMP_VOICE_H
#define SI_LMP_VOICE_H

#include "bluetooth/lmp.h"

enum {
    ESCO_EV3 = 7,
    ESCO_EV4 = 12,
    ESCO_EV5 = 13,
    ESCO_2_EV3 = 38,
    ESCO_3_EV3 = 55,
    ESCO_2_EV5 = 44,
    ESCO_3_EV5 = 61,
    ESCO_2_MBPS = 1 << 5,
    ESCO_3_MBPS = 1 << 6,
};

EscoConnection *lmp_esco_open(LmpConnection *connection);
void lmp_connection_request(RadioLink *link, uint8_t link_type);
void lmp_voice_request(LmpConnection *connection, const uint8_t *payload);
void lmp_extended_voice_request(LmpConnection *connection, const uint8_t *payload);

#endif
