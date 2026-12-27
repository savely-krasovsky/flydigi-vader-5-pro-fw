#include "usb/media.h"
#include "reconstruction/ram.h"
#include "usb/endpoint.h"

/* The bulk error path makes a short call to the IN stall handler. */
#pragma code_seg(".text.mass_stall_tx")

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
    controller.mass->reply.status = status;
    if (out)
        usb_write_rx_csr(1, SEND_STALL);
    else
        status = mass_stall_tx();
    controller.mass->reply.residue = 0;
    controller.mass->reply.status = status;
    controller.mass->error = error;
}

#pragma code_seg()
