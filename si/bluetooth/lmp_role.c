#include "bluetooth/lmp_role.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/transport.h"

enum { ROLE_CHANGE = 18 };

void lmp_role_changed(unsigned role, RadioLink *link, unsigned status)
{
    lmp_emit_event(ROLE_CHANGE, "1A1", status, link->address, (uint8_t)role);
}

void lmp_resume_encryption(LmpConnection *connection)
{
    if (connection->encryption_status & RESUME_PENDING) {
        connection->encryption_status &= ~RESUME_PENDING;
        lmp_response(connection, "11", 254, 24);
    }
}
