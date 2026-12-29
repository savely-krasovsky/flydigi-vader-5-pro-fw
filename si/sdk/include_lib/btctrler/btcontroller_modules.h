#ifndef SI_BTCONTROLLER_MODULES_H
#define SI_BTCONTROLLER_MODULES_H

#include <stdint.h>

enum { BT_MODULE_CLASSIC = 1, BT_MODULE_LE = 2 };

/* The application supplies this mask to the BR23 controller archive. */
extern const int config_btctler_modules;

/* A Classic profile supplies the storage. The controller manages its contents. */
extern uint32_t acl_tx_pool[];
extern uint32_t acl_rx_pool[];

#endif
