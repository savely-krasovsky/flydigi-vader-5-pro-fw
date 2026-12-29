#ifndef SI_CLASSIC_ACL_H
#define SI_CLASSIC_ACL_H

#include <stdint.h>

struct AclReplies;

void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle, struct AclReplies *replies);

#endif
