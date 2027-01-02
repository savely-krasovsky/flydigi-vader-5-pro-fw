#ifndef SI_BTCONTROLLER_MODULES_H
#define SI_BTCONTROLLER_MODULES_H

#include <stdint.h>

enum { BT_MODULE_CLASSIC = 1, BT_MODULE_LE = 2 };

/* The BR23 controller and its RF libraries read these application settings. */
extern const int config_btctler_modules;
extern const int config_btctler_single_carrier_en;
extern const uint8_t log_tag_const_d_Analog;
extern const uint8_t log_tag_const_i_HCI_LMP;

/* VM key for the board's 20-byte radio calibration record. */
extern const uint16_t config_btctler_trim_id;

/* SI initializes both ACL pools whenever it starts the controller, even
 * with an LE-only vendor mask. This minimum covers just the allocator. */
enum { BT_ACL_MIN_POOL_SIZE = 56 };
extern uint32_t acl_tx_pool[];
extern uint32_t acl_rx_pool[];

#endif
