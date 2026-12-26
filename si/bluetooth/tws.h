#ifndef SI_TWS_H
#define SI_TWS_H

#include "bluetooth/lmp.h"

enum { TWS_RESET = 22 };

int tws_keys_build(LmpConnection *link, uint8_t *output, int option);
void tws_keys_sent(LmpConnection *link);
void tws_keys_receive(LmpConnection *link, uint8_t *data, int length);
int tws_keys_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_keys_event(LmpConnection *link, int event);

typedef struct {
    unsigned pending : 1;
    unsigned sent : 1;
    unsigned flag : 1;
    unsigned command : 4;
    unsigned length : 8;
    unsigned : 17;
    uint8_t data[32];
} SbcMessage;

_Static_assert(sizeof(SbcMessage) == 36 && offsetof(SbcMessage, data) == 4, "SBC message");

extern SbcMessage sbc_messages[2];
int tws_sbc_build(LmpConnection *link, uint8_t *output, int option);
void tws_sbc_sent(LmpConnection *link);
void tws_sbc_receive(LmpConnection *link, uint8_t *data, int length);
int tws_sbc_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_sbc_event(LmpConnection *link, int event);

#endif
