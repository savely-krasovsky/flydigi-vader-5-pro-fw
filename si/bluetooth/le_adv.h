#ifndef SI_LE_ADV_H
#define SI_LE_ADV_H

#include "bluetooth/le_link.h"

/* HCI LE Set Advertising Parameters has no padding after its last byte. */
typedef struct {
    uint8_t minimum[2], maximum[2], mode, address_kind;
    LeAddress peer;
    uint8_t channels, filter;
} AdvParameters;

typedef struct {
    uint8_t length, bytes[31];
} AdvData;

typedef struct {
    LeSlot *slot;
    LeAddress local, peer;
    unsigned timer;
} Advertiser;

extern uint8_t le_request_rejected;
LeSlot *le_advertising_slot(void);
void le_filter_request(const struct LeReceive *packet);
uint8_t le_adv_restart(void);
void le_adv_handoff(void);
uint8_t le_adv_parameters(const uint8_t *parameters);
void le_adv_data(const uint8_t *parameters);
void le_scan_response(const uint8_t *parameters);
uint8_t le_adv_enable(void);
uint8_t le_adv_disable(void);

#endif
