#ifndef SI_BLUETOOTH_TWS_STREAM_H
#define SI_BLUETOOTH_TWS_STREAM_H

#include "sdk/btctrler/tws_data.h"
#include "kernel/buffer.h"

typedef struct {
    uint8_t state;
    uint8_t rx_state;
    TwsDataState data;
    ListHead pending;
    struct LmpConnection *connection;
    BufferPool *tx;
} TwsStream;

extern TwsStream tws_stream;

#endif
