#ifndef SI_HOST_H
#define SI_HOST_H

#include <stdint.h>

void host_task(void);
void le_acl(const uint8_t *packet, uint8_t handle_low);
void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle);
void host_acl(uint8_t *packet, uint16_t length);

#endif
