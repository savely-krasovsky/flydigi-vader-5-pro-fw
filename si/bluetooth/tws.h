#ifndef SI_TWS_H
#define SI_TWS_H

#include "bluetooth/lmp.h"

enum { TWS_RESET = 22, TWS_MEDIA_CHANNEL = 12 };

void tws_list_join(ListHead *next, ListHead *previous);
void tws_list_append(ListHead *entry, ListHead *head);
TransmitPacket *tws_tx_alloc(unsigned size);
unsigned tws_tx_space(void);
void tws_request(unsigned task);

int tws_media_build(LmpConnection *link, uint8_t *output, int option);
void tws_media_sent(LmpConnection *link);
int tws_media_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_media_receive(LmpConnection *link, uint8_t *data, int length);
void tws_media_event(LmpConnection *link, int event, void *context);

typedef struct {
    uint8_t edr, afh, rx_enabled, tx_enabled;
    uint16_t supervision, reserved;
    uint8_t channels[10];
    int16_t phase;
    uint8_t key[16];
    uint32_t instant, offset;
} TwsLinkState;

_Static_assert(sizeof(TwsLinkState) == 44 && offsetof(TwsLinkState, channels) == 8 &&
                   offsetof(TwsLinkState, key) == 20 && offsetof(TwsLinkState, instant) == 36,
               "TWS link state");

extern uint8_t tws_esco_countdown;
int tws_link_build(LmpConnection *connection, uint8_t *output, int option);
int tws_link_exchange(LmpConnection *connection, uint8_t *data, int length, uint8_t *reply);
int tws_slot_build(LmpConnection *connection, uint8_t *output, int option);
int tws_slot_exchange(LmpConnection *connection, uint8_t *data, int length, uint8_t *reply);
void tws_slot_receive(LmpConnection *connection, uint8_t *data, int length);

int tws_lmp_build(LmpConnection *link, uint8_t *output, int option);
void tws_lmp_sent(LmpConnection *link);
int tws_lmp_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
int tws_afh_build(LmpConnection *link, uint8_t *output, int option);
void tws_afh_sent(LmpConnection *link);
int tws_afh_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_afh_receive(LmpConnection *link, uint8_t *data, int length);

int tws_power_build(LmpConnection *link, uint8_t *output, int option);
int tws_power_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_power_receive(LmpConnection *link, uint8_t *data, int length);

int tws_call_build(LmpConnection *link, uint8_t *output, int option);
void tws_call_sent(LmpConnection *link);
void tws_call_receive(LmpConnection *link, uint8_t *data, int length);
int tws_call_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_call_event(LmpConnection *link, int event, void *context);

int tws_keys_build(LmpConnection *link, uint8_t *output, int option);
void tws_keys_sent(LmpConnection *link);
void tws_keys_receive(LmpConnection *link, uint8_t *data, int length);
int tws_keys_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_keys_event(LmpConnection *link, int event, void *context);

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
void tws_sbc_event(LmpConnection *link, int event, void *context);

#endif
