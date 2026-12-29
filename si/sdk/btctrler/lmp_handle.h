#ifndef SI_LMP_HANDLE_H
#define SI_LMP_HANDLE_H

#include "sdk/btctrler/lmp.h"
#include <stdint.h>

void classic_reset(void);

int classic_disconnect(unsigned handle, uint8_t reason);
LmpConnection *lmp_by_handle(unsigned handle);
LmpConnection *lmp_by_esco(unsigned handle);
void lmp_send_acl(const uint8_t *packet, unsigned size);

#endif
