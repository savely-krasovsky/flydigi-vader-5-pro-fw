#ifndef SI_TWS_H
#define SI_TWS_H

#include "sdk/btctrler/lmp.h"

/* TwsChannel.id: how the peer addresses a channel. */
enum TwsChannelId {
    TWS_LINK_CHANNEL = 1,
    TWS_LMP_CHANNEL = 2,
    TWS_AFH_CHANNEL = 3,
    TWS_DATA_CHANNEL = 6,
    TWS_SBC_CHANNEL = 7,
    TWS_KEYS_CHANNEL = 8,
    TWS_CALL_CHANNEL = 9,
    TWS_POWER_CHANNEL = 10,
    TWS_MEDIA_CHANNEL = 12,
    TWS_SLOT_CHANNEL = 13,
};

/* The second argument of TwsChannel.event. */
enum TwsEvent {
    TWS_RESET = 22,
    TWS_MORE_DATA = 29,
    TWS_LAST_DATA = 31,
    /* Both clear the state of the SBC channel. Their meaning is unknown. */
    TWS_EVENT_36 = 36,
    TWS_EVENT_37 = 37,
    TWS_MEDIA_SENT = 51,
    TWS_MEDIA_LAST = 52,
    TWS_MEDIA_ACK = 53,
};

/* A channel of the protocol between two paired devices. build()
 * and exchange() return the bytes that they put into the frame. */

typedef struct {
    uint8_t id, group;
    int (*build)(LmpConnection *, void *, int);
    void (*sent)(LmpConnection *);
    int (*exchange)(LmpConnection *, void *, int, void *);
    void (*acknowledged)(LmpConnection *);
    void (*receive)(LmpConnection *, void *, int);
    void (*event)(LmpConnection *, int, void *);
} TwsChannel;

_Static_assert(sizeof(TwsChannel) == 28 && offsetof(TwsChannel, build) == 4 &&
                   offsetof(TwsChannel, exchange) == 12 && offsetof(TwsChannel, event) == 24,
               "TWS channel registry");

/* BR23 collects records by numbered section. The slot can differ from the wire ID. */
#define REGISTER_TWS_CHANNEL(name, slot)                                                           \
    static const TwsChannel name __attribute__((section(".tws_sync_channel." #slot), used))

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

#endif
