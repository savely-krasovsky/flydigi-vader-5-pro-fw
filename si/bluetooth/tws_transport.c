#include "base/state.h"
#include "bluetooth/tws.h"
#include "bluetooth/tws_stream.h"
#include "kernel/buffer.h"

MODULE_STATE uint8_t tws_requests;

unsigned tws_tx_space(void)
{
    return buffer_largest(tws_stream.tx);
}

void tws_request(unsigned task)
{
    tws_requests |= 1u << task;
}
