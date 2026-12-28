#include "usb/endpoint.h"
#include "usb/mass_state.h"
#include "usb/media.h"

MassResult mass_stall_tx(void)
{
    enum { SEND_STALL = 1u << 4 };
    usb_write_tx_csr(1, SEND_STALL);
    MassResult status = MASS_COMMAND_FAILED;
    return status;
}

uint32_t mass_read_be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

void mass_error(bool out, uint8_t error)
{
    enum { SEND_STALL = 1u << 5 };
    /* Mark failure before halting EP1. The active storage context
     * can change while the controller services the stall. */
    MassResult status = MASS_COMMAND_FAILED;
    mass_state.storage->reply.status = status;
    if (out)
        usb_write_rx_csr(1, SEND_STALL);
    else
        status = mass_stall_tx();
    mass_state.storage->reply.residue = 0;
    mass_state.storage->reply.status = status;
    mass_state.storage->error = error;
}
