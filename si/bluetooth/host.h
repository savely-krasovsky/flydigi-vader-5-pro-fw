#ifndef SI_HOST_H
#define SI_HOST_H

#include <stdint.h>

struct AclReplies;

void host_task(void);
void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply);
void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle, struct AclReplies *replies);
void host_acl(uint8_t *packet, uint16_t length);

#endif
