#ifndef SI_BLUETOOTH_LE_SESSION_H
#define SI_BLUETOOTH_LE_SESSION_H

#include "include_lib/btstack/att.h"
#include "include_lib/btstack/product.h"
#include "include_lib/btstack/serial.h"
#include "sdk/btstack/smp.h"

typedef struct {
    uint16_t channel;
    LeRequest request;
    uint8_t subscribed;
    SerialFrame write;
    uint8_t received;
    uint8_t advertising_step;
    AdvertisedName advertisement;
    uint8_t name_size;
    SmpState smp;
    uint8_t local_key[16];
    uint8_t address[6];
    uint8_t peer_address_type;
    uint8_t enabled;
} LeSession;

extern LeSession le_session;

/* The identifier of the last LE signaling request. */
extern uint8_t le_signal_id;

#endif
