#ifndef SI_ATTRIBUTES_H
#define SI_ATTRIBUTES_H

#include "sdk/btstack/acl_reply.h"
#include "include_lib/btstack/att.h"
#include <stdint.h>

void att_read(unsigned handle, const AttBearer *bearer, AclPrimary *reply);
void att_read_blob(uint16_t handle);

#endif
