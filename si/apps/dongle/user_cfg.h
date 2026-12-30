#ifndef SI_GAMEPAD_USER_CFG_H
#define SI_GAMEPAD_USER_CFG_H

#include <stdint.h>

/* The address of this controller, six bytes. */
const uint8_t *bluetooth_address(void);
void user_config_load(void);

#endif
