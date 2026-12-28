#ifndef SI_LE_ACL_H
#define SI_LE_ACL_H

#include "bluetooth/acl_reply.h"
#include <stdint.h>

void att_write_request(uint16_t handle, const uint8_t *packet);
void att_write_command(const uint8_t *packet, int length, AclPrimary *reply);

#endif
