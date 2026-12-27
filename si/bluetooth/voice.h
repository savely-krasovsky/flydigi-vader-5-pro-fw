#ifndef SI_CLASSIC_VOICE_H
#define SI_CLASSIC_VOICE_H

#include "bluetooth/baseband.h"

enum { VOICE_HALF = 30 };
extern const uint16_t h2_sequence[4];
extern const uint8_t msbc_silence[2 * VOICE_HALF - 2];

typedef struct {
    uint8_t handle;
    uint8_t lt_address : 4;
    uint8_t twin_address : 4;
    uint8_t timing, offset, interval, window;
    uint8_t tx_type, rx_type, air_mode, negotiation;
    uint16_t tx_length, rx_length;
} EscoParameters;

_Static_assert(sizeof(EscoParameters) == 14 && offsetof(EscoParameters, tx_type) == 6 &&
                   offsetof(EscoParameters, rx_type) == 7 &&
                   offsetof(EscoParameters, tx_length) == 10 &&
                   offsetof(EscoParameters, rx_length) == 12,
               "Synchronous link parameters");

enum { VOICE_RETRY_START, VOICE_RETRY_END, VOICE_RETRY_IDLE = UINT8_MAX };
enum { VOICE_LEAD = 2, VOICE_SLOT_REQUEST_PERIOD = 21 };

typedef struct EscoLink {
    uint8_t timer, retry_timer, slot, type;
    uint8_t retry_state, slot_request_age, discard, suspend_rx;
    uint8_t remove_pending, acl_slots, pending_yields, window_reduction;
    uint8_t remote_sequence, setup, switching, before_transmit;
    ListHead transmit, receive;
    ReceivePacket *rx[2];
    TransmitPacket *tx[3];
    EscoParameters parameters;
    uint8_t before_rx_count, rx_count, before_sync[4];
    struct VoiceSync *sync;
} EscoLink;

_Static_assert(offsetof(EscoLink, retry_state) == 4 && offsetof(EscoLink, slot_request_age) == 5 &&
                   offsetof(EscoLink, pending_yields) == 10 &&
                   offsetof(EscoLink, window_reduction) == 11,
               "Synchronous retry state");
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
