#ifndef SI_CLASSIC_VOICE_H
#define SI_CLASSIC_VOICE_H

#include "sdk/btctrler/baseband.h"

/* The link type of the HCI connection events. */
enum LinkType { LINK_TYPE_SCO = 0, LINK_TYPE_ACL = 1, LINK_TYPE_ESCO = 2 };

enum AirMode {
    AIR_MODE_U_LAW = 0,
    AIR_MODE_A_LAW = 1,
    AIR_MODE_CVSD = 2,
    AIR_MODE_TRANSPARENT = 3,
    AIR_MODE_MASK = 3,
};

/* Packet types of LMP_eSCO_link_req. The low four bits are the type code of
 * the baseband header, the bits above them select the EDR rate. */
enum EscoPacketType {
    ESCO_POLL = 0,
    ESCO_EV3 = 7,
    ESCO_EV4 = 12,
    ESCO_EV5 = 13,
    ESCO_2_EV3 = 38,
    ESCO_2_EV5 = 44,
    ESCO_3_EV3 = 55,
    ESCO_3_EV5 = 61,
};

/* The interval of an EV3 link, in slots. */
enum { ESCO_EV3_INTERVAL = 6 };

/* CVSD at rest: alternating bits. */
enum { CVSD_SILENCE = 0xaa };

/* The mSBC frame of 60 bytes takes one 2-EV3 packet or two EV3 ones. */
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

/* EscoLink.retry_state */
enum { VOICE_RETRY_START, VOICE_RETRY_END, VOICE_RETRY_IDLE = UINT8_MAX };
/* The radio is prepared this many slots before the anchor. After this many
 * packets the peers of other links are asked again for single-slot packets. */
enum { VOICE_LEAD = 2, VOICE_SLOT_REQUEST_PERIOD = 21 };

/* Baseband.last_sequence before the first packet. Differs from both states of
 * VOICE_SEQUENCE. */
enum { VOICE_NO_SEQUENCE = 0x55 };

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

uint8_t radio_voice_type(uint8_t type);
void radio_voice_anchor(void *context);
void radio_voice_open(RadioLink *link, EscoParameters *parameters, unsigned type);

#endif
