#ifndef SI_LE_ACL_H
#define SI_LE_ACL_H

#include "sdk/btstack/acl_reply.h"
#include <stdint.h>

/* Accept the connection parameters that the central proposes. */
void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply);
void att_write_request(uint16_t handle, const uint8_t *packet);
void att_write_command(const uint8_t *packet, int length, AclPrimary *reply);

#endif
