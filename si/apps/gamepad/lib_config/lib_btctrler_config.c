#include "apps/gamepad/include/app_config.h"
#include "btctrler/btcontroller_modules.h"
#include <stdint.h>

const int config_btctler_modules = BT_MODULE_CLASSIC | BT_MODULE_LE;

uint32_t acl_tx_pool[CONFIG_BT_TX_BUFF_SIZE / sizeof(uint32_t)];
uint32_t acl_rx_pool[CONFIG_BT_RX_BUFF_SIZE / sizeof(uint32_t)];

_Static_assert(sizeof acl_tx_pool > 0 && sizeof acl_rx_pool > 0,
               "Classic Bluetooth needs both ACL pools");
_Static_assert(sizeof acl_tx_pool == CONFIG_BT_TX_BUFF_SIZE &&
                   sizeof acl_rx_pool == CONFIG_BT_RX_BUFF_SIZE,
               "BR23 ACL storage requires whole words");
