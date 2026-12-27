#ifndef SI_CLASSIC_VOICE_H
#define SI_CLASSIC_VOICE_H

#include "bluetooth/baseband.h"

typedef struct {
    uint8_t sequence, bank;
} VoiceState;

extern VoiceState voice_state;

typedef struct {
    uint8_t handle;
    uint8_t lt_address : 4;
    uint8_t twin_address : 4;
    uint8_t timing, offset, interval, window;
    uint8_t tx_type, rx_type, air_mode, negotiation;
    uint16_t tx_length, rx_length;
} EscoParameters;

_Static_assert(sizeof(EscoParameters) == 14 && offsetof(EscoParameters, tx_length) == 10,
               "Synchronous link parameters");

typedef struct EscoLink {
    uint8_t timer, retry_timer, slot, type;
    uint8_t state, max_slots, discard, suspend_rx;
    uint8_t remove_pending, acl_slots, adjust_window, remote_toggle;
    uint8_t remote_sequence, setup, switching, before_transmit;
    ListHead transmit, receive;
    ReceivePacket *rx[2];
    TransmitPacket *tx[3];
    EscoParameters parameters;
    uint8_t before_rx_count, rx_count, before_sync[4];
    struct VoiceSync *sync;
} EscoLink;

_Static_assert(sizeof(EscoLink) == 76 && offsetof(EscoLink, transmit) == 16 &&
                   offsetof(EscoLink, receive) == 24 && offsetof(EscoLink, rx) == 32 &&
                   offsetof(EscoLink, tx) == 40 && offsetof(EscoLink, parameters) == 52 &&
                   offsetof(EscoLink, rx_count) == 67 && offsetof(EscoLink, sync) == 72,
               "Synchronous radio link");

void radio_voice_buffers(void);
void radio_voice_disable(unsigned channel);
void radio_voice_slots(unsigned mask);
void radio_voice_schedule(unsigned mask, bool transmit, bool receive);
int radio_voice_yield(RadioLink *link);
void radio_voice_retry(void *context);
void radio_voice_trim(void);
unsigned radio_voice_space(unsigned index, unsigned size);
uint8_t radio_voice_type(uint8_t type);
unsigned radio_voice_delay(RadioLink *link);
void radio_voice_anchor(void *context);
void radio_voice_tick(void *context);
void radio_voice_open(RadioLink *link, EscoParameters *parameters, unsigned type);
void radio_voice_close(RadioLink *link);

#endif
