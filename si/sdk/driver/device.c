#include "driver/devices.h"
#include "driver/p33.h"

void devices_start(void)
{
    for (const struct dev_node *node = device_node_begin; node < device_node_end; node++) {
        if (node->ops && node->ops->init && node->ops->init(node, node->priv_data))
            p33_reset();
    }
}
