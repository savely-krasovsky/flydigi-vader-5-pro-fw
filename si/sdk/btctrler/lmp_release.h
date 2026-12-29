#ifndef SI_LMP_RELEASE_H
#define SI_LMP_RELEASE_H

#include "sdk/btctrler/lmp.h"
#include <stddef.h>
#include <stdint.h>

enum RoleSwitchState {
    SWITCH_REQUESTED = 1,
    SWITCH_SUCCEEDED,
    SWITCH_FAILED,
    SWITCH_REPORTED,
};

typedef struct RoleSwitch {
    void *context;
    uint32_t instant;
    uint16_t offset;
    uint8_t retries, state /* enum RoleSwitchState */, timer, timeout, complete, changed;
    uint32_t clock;
} RoleSwitch;

_Static_assert(sizeof(RoleSwitch) == 20 && offsetof(RoleSwitch, instant) == 4 &&
                   offsetof(RoleSwitch, offset) == 8 && offsetof(RoleSwitch, state) == 11 &&
                   offsetof(RoleSwitch, timer) == 12 && offsetof(RoleSwitch, timeout) == 13 &&
                   offsetof(RoleSwitch, changed) == 15,
               "Role switch timing");

void lmp_role_open(LmpConnection *connection);
void lmp_role_close(LmpConnection *connection);
void lmp_esco_close(LmpConnection *connection, uint8_t reason);
void lmp_random_rejected(LmpConnection *connection);
void lmp_connection_complete(RadioLink *link, uint8_t status, unsigned handle, unsigned type);
void lmp_authentication_complete(unsigned handle, unsigned status);
void lmp_release_connections(void);
void lmp_connection_timeout(void *context);

void lmp_free(void *data);

void radio_acl_enable(RadioLink *link);

#endif
