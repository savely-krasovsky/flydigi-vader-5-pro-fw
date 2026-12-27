#ifndef SI_LMP_RECEIVE_H
#define SI_LMP_RECEIVE_H

#include "bluetooth/lmp.h"

enum {
    LMP_REJECTED_EXT = 2,
    LMP_ESCO_LINK_REQUEST = 12,
    LMP_FEATURE_NOT_SUPPORTED = 26,
};

void lmp_receive_capability(LmpConnection *connection, const uint8_t *io);
void lmp_receive_public_key(LmpConnection *connection, const uint8_t *payload);
void radio_acl_enable(RadioLink *link);
void lmp_power_increase(LmpConnection *connection);
void lmp_report_key_sizes(LmpConnection *connection);

#endif
