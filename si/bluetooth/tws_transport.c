#include "bluetooth/tws.h"
#include "reconstruction/ram.h"
#include "system/buffer.h"

unsigned tws_tx_space(void)
{
    return buffer_largest(controller.tws_tx);
}

void tws_request(unsigned task)
{
    controller.tws_requests |= 1u << task;
}
