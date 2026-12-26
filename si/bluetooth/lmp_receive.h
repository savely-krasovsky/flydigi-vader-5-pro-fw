#ifndef SI_LMP_RECEIVE_H
#define SI_LMP_RECEIVE_H

#include "bluetooth/lmp.h"

typedef struct {
    uint8_t calibrating;
    uint32_t status;
} LmpVendorState;

_Static_assert(sizeof(LmpVendorState) == 8 && offsetof(LmpVendorState, status) == 4,
               "LMP calibration and test state");

extern LmpVendorState lmp_vendor;
void lmp_receive_capability(LmpConnection *connection, const uint8_t *io);
void lmp_receive_public_key(LmpConnection *connection, const uint8_t *payload);
void radio_acl_enable(RadioLink *link);
bool radio_tx_empty(RadioLink *link);
void lmp_power_increase(LmpConnection *connection);
void lmp_report_key_sizes(LmpConnection *connection);
void sniff_refused(LmpConnection *connection);
void unsniff_refused(LmpConnection *connection);
void lmp_random_rejected(LmpConnection *connection);

#endif
