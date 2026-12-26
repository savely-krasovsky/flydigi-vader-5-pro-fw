#ifndef SI_LMP_RELEASE_H
#define SI_LMP_RELEASE_H

#include "bluetooth/lmp.h"

typedef struct RoleSwitch {
    void *context;
    uint32_t instant;
    uint16_t offset;
    uint8_t retries, state, timer, timeout, complete, changed;
    uint32_t clock;
} RoleSwitch;

_Static_assert(sizeof(RoleSwitch) == 20 && offsetof(RoleSwitch, timer) == 12, "Role switch timers");

void lmp_role_open(LmpConnection *connection);
void lmp_role_close(LmpConnection *connection);
void lmp_esco_close(LmpConnection *connection, uint8_t reason);
void lmp_cipher_close(LmpConnection *connection);
void lmp_connection_complete(RadioLink *link, uint8_t status, unsigned handle, unsigned type);
void lmp_authentication_complete(unsigned handle, unsigned status);
void lmp_release_connections(void);
void lmp_connection_timeout(void *context);

#endif
