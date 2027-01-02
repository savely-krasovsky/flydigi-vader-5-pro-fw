#ifndef SI_LE_ACL_H
#define SI_LE_ACL_H

#include <stdint.h>

/* Accept the connection parameters that the central proposes. */
void le_parameter_update(uint16_t handle, uint8_t identifier, uint8_t *reply);

#endif
