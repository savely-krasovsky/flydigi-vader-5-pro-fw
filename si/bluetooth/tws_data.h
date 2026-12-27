#ifndef SI_TWS_DATA_H
#define SI_TWS_DATA_H

#include "bluetooth/tws.h"

enum { TWS_DATA_CHANNEL = 6, TWS_CLOCKS = 12, TWS_FLUSH_AUDIO = 255 };
enum { TWS_ANNOUNCED = 1, TWS_RETRANSMIT = 2, TWS_COPIED = 4 };
enum { TWS_MORE_DATA = 29, TWS_LAST_DATA = 31 };

/* The controller can change either byte or reset the pair in one
 * halfword. A refill also restores the retry budget and mode together. */
typedef union {
    struct {
        uint8_t stalls, recovery;
    };
    uint16_t word;
} TwsAudioFlow;

typedef struct {
    uint8_t enabled, reserved, missing_count, discard_count;
    TwsAudioFlow audio;
    uint16_t offset;
    uint32_t discard[2], missing[TWS_CLOCKS];
    uint32_t received, acknowledged, reserved_end;
} TwsDataState;

typedef struct {
    uint32_t acknowledged;
    uint8_t type, count;
    uint16_t reserved;
    uint32_t clocks[];
} TwsDataRequest;

typedef struct {
    uint16_t length, reserved;
    uint32_t clock, sequence;
} TwsDataDescriptor;

typedef struct {
    uint8_t count, ready;
    uint16_t offset;
    uint32_t received;
    TwsDataDescriptor entries[];
} TwsDataReply;

_Static_assert(sizeof(TwsAudioFlow) == 2 && offsetof(TwsAudioFlow, recovery) == 1 &&
                   offsetof(TwsDataState, audio) == 4,
               "Audio recovery state");
_Static_assert(sizeof(TwsDataState) == 76 && offsetof(TwsDataState, missing) == 16 &&
                   offsetof(TwsDataState, received) == 64,
               "Data channel state");
_Static_assert(sizeof(TwsDataRequest) == 8 && sizeof(TwsDataDescriptor) == 12 &&
                   offsetof(TwsDataReply, entries) == 8,
               "TWS data exchange");

int tws_data_build(LmpConnection *link, uint8_t *output, int option);
int tws_data_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply);
void tws_data_receive(LmpConnection *link, uint8_t *data, int length);
void tws_data_event(LmpConnection *link, int event, void *context);

#endif
