#ifndef SI_LMP_VOICE_H
#define SI_LMP_VOICE_H

#include "bluetooth/lmp.h"

EscoConnection *lmp_esco_open(LmpConnection *connection);
void lmp_connection_request(RadioLink *link, uint8_t link_type);
void lmp_voice_request(LmpConnection *connection, const uint8_t *payload);
void lmp_extended_voice_request(LmpConnection *connection, const uint8_t *payload);

#endif
