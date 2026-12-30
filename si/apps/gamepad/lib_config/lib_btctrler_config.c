#include "app_config.h"
#include "btctrler/btcontroller_modules.h"
#include <stdint.h>

const int config_btctler_modules = BT_MODULE_CLASSIC | BT_MODULE_LE;
const int config_btctler_single_carrier_en = 0;

uint32_t acl_tx_pool[CONFIG_BT_TX_BUFF_SIZE / sizeof(uint32_t)];
uint32_t acl_rx_pool[CONFIG_BT_RX_BUFF_SIZE / sizeof(uint32_t)];

_Static_assert(sizeof acl_tx_pool >= BT_ACL_MIN_POOL_SIZE &&
                   sizeof acl_rx_pool >= BT_ACL_MIN_POOL_SIZE,
               "Classic Bluetooth needs room for both ACL pool headers");
_Static_assert(sizeof acl_tx_pool == CONFIG_BT_TX_BUFF_SIZE &&
                   sizeof acl_rx_pool == CONFIG_BT_RX_BUFF_SIZE,
               "BR23 ACL storage requires whole words");
