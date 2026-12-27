#ifndef SI_HOST_H
#define SI_HOST_H

#include <stdint.h>

struct AclReplies;

void host_task(void);
void le_acl(const uint8_t *packet, uint8_t handle_low, struct AclReplies *replies);
void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle, struct AclReplies *replies);
void host_acl(uint8_t *packet, uint16_t length);

#endif
