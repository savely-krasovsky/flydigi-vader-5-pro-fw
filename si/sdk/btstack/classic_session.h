#ifndef SI_BLUETOOTH_CLASSIC_SESSION_H
#define SI_BLUETOOTH_CLASSIC_SESSION_H

#include "include_lib/btstack/channels.h"
#include "sdk/btstack/services.h"

typedef struct {
    Channels channels;
    uint16_t channel_argument;
    uint8_t channel_service;
    uint16_t channel;
    uint8_t request_id;
    uint8_t sdp_phase;
    SdpTransfer sdp;
} ClassicSession;

extern ClassicSession classic_session;

#endif
